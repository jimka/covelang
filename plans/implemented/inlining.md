---
depends-on: [std-io]
---

# Inlining — Implementation Plan

## Overview

Add two ways to inline calls across modules. Today every Cove function is defined only in its module's `.c`, so without LTO a call into another module stays a real call. `stdout.write(s)` calls `std__io__FILE__write`, which calls `fputs`.

- **`inline` on a function** (C's keyword, impl functions included) is a hint. An exported `inline` function gets a `static inline` copy of its body in its module's header. Every call of the function, in any module, calls that copy, and the C compiler may inline it. The original definition stays in the module's `.c`, so `&f` and C callers still reach one function.
- **`[[inline]]` before a statement** inlines every call of a Cove function in that statement, nested calls included. Each callee gets a second copy carrying `[[gnu::always_inline]]`: in its module's header for an exported function, or after the function in its module's `.c` for a `static` one. A call that cannot be inlined is an error.

Cove inlines nothing itself. It places bodies where the C compiler sees them. The change touches the parser ([src/parse/parse_stmt.cpp](src/parse/parse_stmt.cpp)), the type checker (a new `src/sema/check_inline.cpp` plus hooks in [src/sema/check.cpp](src/sema/check.cpp) and [src/sema/check_expr.cpp](src/sema/check_expr.cpp)), and the C backend ([src/backend/emit_c.cpp](src/backend/emit_c.cpp), [src/backend/c_printer.cpp](src/backend/c_printer.cpp), [src/backend/c_statements.cpp](src/backend/c_statements.cpp)). Nine of `std::io`'s ten `FILE` methods become `inline`. The spec gets section 7.5 and an open question in section 8.

**Budget: 180 lines of `src/` code (no blanks or comments), about 280 with this repo's doc comments and blank lines.** The estimate is 170 code lines: parser 8, AST and `Symbol` 6, checker hooks 15, `check_inline.cpp` 90, printer 15, emitter 36. Incremental builds need no code.[^incremental] Tests, docs and `lib/std/io.cove` are outside the budget.

**Start the branch from `main`**, which has the merged `libc-submodules`, `reexports` and `std-io` features. The plan edits `lib/std/io.cove` and relies on `export import`.

---

## Architecture Decisions

### Cove places `static inline` copies of bodies; the C compiler inlines

Two kinds of copy exist. Both are `static inline` functions with the original's result type and parameters.

| Copy | Name | Attributes | Exists when | Where |
|---|---|---|---|---|
| inline copy | `<C name>__inline__` | `[[maybe_unused]]` | the function is exported and defined `inline` | its module's header |
| always-inline copy | `<C name>__always_inline__` | `[[gnu::always_inline, maybe_unused]]` | an `[[inline]]` call names the function | its module's header if exported; its module's `.c`, after the function, if `static` |

Calls are redirected; the original stays:

| Cove call | Printed callee |
|---|---|
| `calc::twice(3)`, `twice` exported and `inline` | `calc__twice__inline__(3)` |
| `[[inline]] n = calc::add(1, calc::twice(2));` | `calc__add__always_inline__(1, calc__twice__always_inline__(2))` |
| `[[inline]] stdout.write("x");` | `std__io__FILE__write__always_inline__(stdout, "x")` |
| `int (*p)(int) = calc::twice;` | `calc__twice` (the original: only calls are redirected) |

Every copy is `static`, so no `inline` function with external linkage appears in the generated C, and C23's rules for those (6.7.4) never apply. A body may therefore call a C header's `static inline` function.[^static-copies] `gnu::always_inline` is honored by gcc 13 and clang 18 at every optimization level.[^always-inline] `maybe_unused` keeps `-Wall` quiet.[^maybe-unused]

The precedent for recording a decision in the checker and printing it in the backend is `Expr::method` and `Expr::receiver`, set by `Checker::method_call_type` and printed by `call_text` ([src/backend/c_printer.cpp:175](src/backend/c_printer.cpp#L175)). The precedent for code in a module header is the results struct of spec 7.4, written by `emit_declarations` ([src/backend/emit_c.cpp:415](src/backend/emit_c.cpp#L415)). Function bodies in a header are a new pattern: no earlier feature had to put code where other translation units see it.

### A header with bodies includes its imports' headers after its prototypes

A copy's body may call functions of the modules its own module imports. So a module header that holds a copy includes the headers of its direct imports and of the modules they re-export, the same list its `.c` includes today. The includes go after the header's prototypes and before the copies.[^header-includes] A header without copies is unchanged.

```c
/* calc.cove.h */
#ifndef COVE_CALC_H
#define COVE_CALC_H

#include "cove_types.h"

int calc__twice(int x);
[[maybe_unused]] static inline int calc__twice__inline__(int x);
int calc__add(int a, int b);
[[gnu::always_inline, maybe_unused]] static inline int calc__add__always_inline__(int a, int b);

#include "ring.cove.h"
#line 7 "calc.cove"
[[maybe_unused]] static inline int calc__twice__inline__(int x) {
#line 7 "calc.cove"
    return 2 * x;
#line 7 "calc.cove"
}
#line 9 "calc.cove"
[[gnu::always_inline, maybe_unused]] static inline int calc__add__always_inline__(int a, int b) {
#line 9 "calc.cove"
    return a + b;
#line 9 "calc.cove"
}

#endif
```

The copies' `#line` directives point at the callee's source, as its own definition's do.

### The original of an exported `inline` function is printed without `inline`

`calc.c` keeps `int calc__twice(int x) { … }`, without the `inline` it was written with.[^drop-inline] A `static inline` function is printed as today and gets no inline copy, since only its module can call it.

### What a copy's body may hold

One rule list serves both markers. It follows from a copy being a second function in another translation unit:

- **No `static` local that is not `const`.** Each copy would get its own object. `static const char digits[] = "…";` is allowed.[^const-static]
- **For an exported function, no use of a `static` function or variable of its module.** Its copies are in the header, where those names are not declared. This holds even when every `[[inline]]` call is in the function's own module.[^static-rule] A `static` function's always-inline copy is in its own `.c` and may use them.

`[[inline]]` adds three rules of its own: the callee must have a body Cove sees (not a prototype only), must not be variadic (gcc cannot inline `va_start`), and must not be the function the call is in. A cycle of `[[inline]]` calls through several functions is left to the C compiler.[^recursion]

The checker enforces the list for an exported `inline` function when it finishes that function's body, and for each `[[inline]]` call in a pass after every body is checked, because the callee's body may come later (another module, a cycle).

### `[[inline]]` marks a leaf statement

`[[inline]]` may mark an expression statement, a `return`, a block-scope declaration, or a destructuring declaration (spec 6.3). On any other statement (a block, `if`, a loop, `switch`, a label, `;`) it is an error.[^statement-kinds] On a file-scope declaration or an impl function it is an error that points to `inline`. "Every call in the statement" then means every call the checker types while checking that statement: method calls, promoted methods, `T::f()`, `T::Tr::f()`, `Tr::m(p)`, calls in arguments, initializers and compound literals.

In C23 an attribute before a declaration belongs to the declared name. The parser moves `[[inline]]` from a block-scope declaration, or from the first element of a destructuring declaration, to `Stmt::attrs`, so the checker reads it in one place.[^decl-attr] `inline` joins `export` and `discardable` in `is_cove_attribute`, so the C compiler never sees it.

### Calls of C functions, macros and function pointers in an `[[inline]]` statement are left alone

In `[[inline]] x = f(strlen(s));`, `f` is inlined and `strlen` stays an ordinary call. A statement whose calls are all of C functions, macros or function pointers is an error, so `[[inline]]` is never silently a no-op. A Cove function with only a prototype is still an error. The user accepted this reading of decision 5 (decision 6).[^c-callees]

### No inlining logic in the build

A project compiles each module's object when a file its `.d` dependency file lists changed. Every module's `.c` includes the headers of the modules it calls, and the copies live in those headers, so editing a copied body recompiles every caller. Editing a body that has no copy changes only its module's `.c`.[^incremental]

---

## Decisions Made by the User

1. Two markers, either of which a programmer can use: C's `inline` keyword on a Cove function, impl functions included, and the C23 statement attribute `[[inline]] f(x);`.
2. `inline` is only a hint for now, with no `always_inline`. Its effect is that the body becomes visible to the modules that call it. Keep it minimal; the long-term direction is open.
3. `[[inline]]` on a statement applies to every call in the statement, as Clang's `[[clang::always_inline]]` statement attribute does: `[[inline]] x = f(g(a));` covers `f` and `g`.
4. `[[inline]]` works on any function whose body Cove can see. The callee need not be `inline`.
5. A call that cannot be inlined is an error: for example a callee with `static` locals, one that uses private names of its own module, a variadic one, or one whose body is not visible.
6. In an `[[inline]]` statement, calls of C functions, macros and function pointers are left alone, and a statement with no call of a Cove function is an error (2026-11-19).
7. `[[inline]]` may mark only an expression statement, a `return`, a block-scope declaration or a destructuring declaration; on any other statement it is an error (2026-11-19).
8. An exported function whose body uses a `static` name of its own module cannot be `[[inline]]`d, even from that module, because its copy lives in the header (2026-11-19).
9. An exported `inline` function with a non-const `static` local, or one using a `static` name of its module, becomes an error, although it compiled before (2026-11-19).

---

## Public API

### AST and symbols

```cpp
// src/parse/ast.h, struct Decl, after has_self
/** Type checking: an `[[inline]]` call names this function, so the backend emits its always-inline copy (spec 7.5). */
bool forced_copy = false;

/** Type checking, for a function definition: its first `static` local that is not const, else an empty name. */
Ident static_local;

/** Type checking, for a function definition: its first use of a `static` function or variable of its module. */
Ident static_name;

// src/parse/ast.h, struct Expr, after receiver
/**
 * Type checking: for a call of an exported `inline` function, or one an `[[inline]]` statement holds, the function
 * whose copy the call calls (spec 7.5).
 */
const Symbol *inline_callee = nullptr;

/** Type checking: with inline_callee, true if the call calls the always-inline copy, from an `[[inline]]` statement. */
bool always_inline = false;

// src/sema/symbols.h, struct Symbol, after is_c_struct
/** An exported function defined `inline`: its module's header holds a copy its calls call (spec 7.5). */
bool is_exported_inline() const;
```

`is_cove_attribute`'s doc comment ([src/parse/ast.h:84](src/parse/ast.h#L84)) lists `export`, `discardable` and `inline`.

### Checker (`src/sema/check_internal.h`)

```cpp
/** A call in an `[[inline]]` statement (spec 7.5), checked once every body has been. */
struct InlineCall {
    Expr *call = nullptr;
    const Symbol *callee = nullptr;
    const Decl *caller = nullptr;  // the function whose body holds the call
};

class Checker {
public:
    // after check_module
    /** Check every call of an `[[inline]]` statement, once every body is checked, and mark the copies (spec 7.5). */
    void check_inline_calls();

private:
    // check_inline.cpp: inlining (spec 7.5)
    const Attribute *inline_statement(const Stmt *stmt);
    static void reject_inline_attribute(const DeclGroup &group);
    void note_call(Expr *call);
    void note_static_use(const NamePath &path);
    void note_static_local(const Stmt *stmt);
    static void check_inline_function(const Decl &function);

    /** The calls of `[[inline]]` statements, in the order checked. */
    std::vector<InlineCall> _inline_calls;

    /** True while the checker checks the expressions of an `[[inline]]` statement. */
    bool _in_inline_statement = false;

    // existing: the function whose body is being checked, no longer const so its static_local and static_name can be set
    Decl *_function = nullptr;
};
```

`check_inline.cpp` keeps its helpers in an anonymous namespace: `is_const_object`, `copy_blocker` and `inline_refusal`.

```cpp
/** What keeps a body out of other translation units: the name that does, null if none, and why. */
struct CopyBlocker {
    const Ident *at = nullptr;
    std::string reason;
};

CopyBlocker copy_blocker(const Decl &function, bool exported);

/** Why `call` cannot call its callee's always-inline copy for a reason other than a copy_blocker, or empty. */
std::string inline_refusal(const InlineCall &call);
```

### Printer (`src/backend/c_printer.h`)

`emit_function_definition` takes the head it prints, so originals and copies share it; it replaces today's `emit_function_definition(out, group, decl)`.

```cpp
/** The name of `function`'s inline copy, `<C name>__inline__`, or its always-inline copy, `<C name>__always_inline__`. */
std::string inline_copy_name(const Symbol &function, bool always);

/**
 * `[[attrs]] <specifiers>[_Noreturn ]<result> <name>(<params>)`: a function's head under `name`, with its group's and
 * declarator's C attributes and the specifiers after the attributes.
 */
std::string function_head(const Decl &function, std::string_view specifiers, const std::string &name);

/** The head of a copy: `[[maybe_unused]]`, or `[[gnu::always_inline, maybe_unused]]`, then `static inline` (spec 7.5). */
std::string inline_copy_head(const Decl &function, bool always);

/** Storage class, function specifiers, alignment and attributes of a group; `inline` only if `with_inline`. */
std::string storage_text(const DeclGroup &group, bool with_inline = true);

/** Emit a function definition under `head`, everything before its body, with `#line` mapping for its body. */
void emit_function_definition(CWriter &out, const Decl &function, const std::string &head);
```

---

## Implementation

### Checker flow

`check_stmt` ([src/sema/check.cpp:165](src/sema/check.cpp#L165)) opens a window around the statement's own expressions:

```cpp
const Attribute *inline_attr = inline_statement(stmt);  // null unless [[inline]] marks a leaf statement
size_t calls_before = _inline_calls.size();
_in_inline_statement = inline_attr != nullptr;
note_static_local(stmt);
// … the existing checks of decl, init, the statement expression, inc, the warn_if_discarded calls, elements …
_in_inline_statement = false;

if (inline_attr != nullptr && _inline_calls.size() == calls_before) {
    error(inline_attr->loc, "'[[inline]]' statement calls no Cove function (spec 7.5)");
}
// … then items, body, else_body as today
```

`check_expr` ([src/sema/check_expr.cpp:28](src/sema/check_expr.cpp#L28)) calls `note_call(expr)` after `compute_type` when `expr->kind == ExprKind::Call`. `check_expr` is memoized, so each call is noted once.

```cpp
void Checker::note_call(Expr *call) {
    const Symbol *callee = called_function(call);

    if (callee == nullptr) {
        return;  // a C function, a macro or a function pointer: left alone
    }

    if (_in_inline_statement) {
        _inline_calls.push_back({call, callee, _function});
    }

    if (callee->is_exported_inline()) {
        call->inline_callee = callee;  // check_inline_calls may upgrade it to the always-inline copy
    }
}
```

`check_inline_calls`, called from `check_types` after the module loop ([src/sema/check.cpp:294](src/sema/check.cpp#L294)), takes the first reason that applies for each recorded call:

```cpp
for (const InlineCall &inline_call : _inline_calls) {
    Decl *body = inline_call.callee->definition;
    std::string reason = inline_refusal(inline_call);  // no body, variadic (body->type->variadic), or itself
    CopyBlocker blocker = reason.empty() ? copy_blocker(*body, !inline_call.callee->is_static) : CopyBlocker{};
    reason += blocker.reason;  // at most one of the two is set

    if (reason.empty()) {
        inline_call.call->inline_callee = inline_call.callee;
        inline_call.call->always_inline = true;
        body->forced_copy = true;
        continue;
    }

    Ident callee = callee_ident(inline_call.call);
    error(callee.loc, "cannot inline '" + callee.name + "()': " + reason + " (spec 7.5)");
    // when blocker.at != nullptr: note(blocker.at->loc, "'" + blocker.at->name + "' is here");
}
```

`copy_blocker` returns `{&function.static_local, "it defines the static local 'n'"}` when that name is set, else, when `exported`, `{&function.static_name, "it uses 'hidden', which is static in its module"}`, else `{}`. `Symbol::definition` is a `Decl *`, so the checker can set `forced_copy` through the `const Symbol *`.

### Emitter

`emit_declarations` ([src/backend/emit_c.cpp:415](src/backend/emit_c.cpp#L415)), function branch, for both the header (`statics == false`) and the `.c`'s forward declarations (`statics == true`):

```cpp
const Decl *decl = primary_decl(*sym);
const Decl *definition = sym->definition;
bool forced = definition != nullptr && definition->forced_copy;
std::string results = results_struct_definition(*decl);
std::string unused = statics && forced ? "[[maybe_unused]] " : "";  // a static original may lose every call
std::string prototype = function_head(*decl, statics ? "static " : "", sym->c_name) + ";";
out.write((results.empty() ? "" : results + "\n") + unused + prototype + "\n");

if (sym->is_exported_inline()) {
    out.write(inline_copy_head(*definition, false) + ";\n");
}

if (forced) {
    out.write(inline_copy_head(*definition, true) + ";\n");
}
```

`emit_module_header` calls a new `emit_header_copies(out, module)` after `emit_declarations`. It walks `sorted_symbols(module)` once. For each exported function with a definition it writes `emit_function_definition(out, *sym->definition, inline_copy_head(*sym->definition, false))` when `is_exported_inline()`, and the same with `true` when `forced_copy`. Before the first copy it writes `"\n" + import_includes(module)`, so a header without copies is unchanged.

`emit_definition(out, decl)` prints a definition of the `.c` file. Its head is `storage_text(group, with_inline) + function_base_text(decl) + " " + named_declarator_text(decl)`, with `with_inline` false for an exported `inline` function.[^drop-inline] Every other specifier is printed as written, so a storage class or `alignas` that C rejects on a function still reaches the C compiler. A `static` function with `forced_copy` is followed by `emit_function_definition(out, decl, inline_copy_head(decl, true))`.

---

## Ordered Implementation Steps

1. **AST and symbols** — [src/parse/ast.h](src/parse/ast.h), [src/parse/ast.cpp](src/parse/ast.cpp), [src/sema/symbols.h](src/sema/symbols.h), [src/sema/collect.cpp](src/sema/collect.cpp).
   - Add `Decl::forced_copy` after `has_self` (line 277), and `Expr::inline_callee` and `Expr::always_inline` after `receiver` (line 470), with the doc comments in Public API.
   - `is_cove_attribute` (ast.cpp line 34): also true for `attr.name == "inline"`. Update its doc comment (ast.h line 84).
   - Declare `Symbol::is_exported_inline()` after `is_c_struct` (symbols.h line 60). Define it after `Symbol::is_c_struct` (collect.cpp line 15): `kind == SymbolKind::Function && !is_static && definition != nullptr && definition->group->is_inline`.
   - Check: `make` builds.
2. **Parser** — [src/parse/parse_stmt.cpp](src/parse/parse_stmt.cpp) `parse_block_item` (lines 22–34).
   - In the declaration branch, right after `parse_declaration`, keep `find_attribute(group->attrs, "inline")` in `Attributes inline_attrs` (empty without one) and remove every unprefixed `inline` attribute from `group->attrs` with `std::erase_if`. Build the statement as today: `parse_destructuring_declaration(loc, group)` when `at(",")`, else the `StmtKind::Decl` statement. Then set `stmt->attrs = std::move(inline_attrs);` and return it. The removal must come before `parse_destructuring_declaration`, whose `check_destructuring_element` rejects attributes on an element.
   - Check: `[[inline]] int n = f();` and `[[inline]] int a, int b = g();` parse; `[[maybe_unused]] int a, int b = g();` still fails with the spec 6.3 element message.
3. **Printer** — [src/backend/c_printer.h](src/backend/c_printer.h), [src/backend/c_printer.cpp](src/backend/c_printer.cpp), [src/backend/c_statements.cpp](src/backend/c_statements.cpp).
   - In `c_printer.cpp`, define `inline_copy_name`, `function_head` and `inline_copy_head` as in Public API. `inline_copy_name` appends the literal `"__inline__"` or `"__always_inline__"`, as `results_struct_type` appends `"__ret"`, with a comment saying generated names end in two underscores after a letter (spec 7.4). `function_head` is `prototype_text`'s body ([src/backend/emit_c.cpp:374](src/backend/emit_c.cpp#L374)) with `specifiers` written after the attributes and `declarator_text(function.type, name + declarator attributes)` in place of `named_declarator_text`. `inline_copy_head` is the attribute text (`[[maybe_unused]] `, or `[[gnu::always_inline, maybe_unused]] `) followed by `function_head(function, "static inline ", inline_copy_name(*function.sym, always))`.
   - `call_text` (line 177): the callee text is `inline_copy_name(*expr->inline_callee, expr->always_inline)` when `inline_callee` is set, else as today.
   - `storage_text` (line 364): add the `with_inline` parameter (default `true` in the header) and write `inline ` only when `group.is_inline && with_inline`.
   - In `c_statements.cpp`, `emit_function_definition` (line 295) becomes `emit_function_definition(out, function, head)`: `out.sync(function.group->loc); out.write(head + " "); emit_compound(out, function.body, 0);`. The heads are built by its callers in `emit_c.cpp` (step 4).
4. **Emitter** — [src/backend/emit_c.cpp](src/backend/emit_c.cpp).
   - Remove `prototype_text` (line 374): its one caller, `emit_declarations`, calls `function_head` directly.
   - Extract the include loop of `emit_module_source` (lines 496–513) into `std::string import_includes(const Module &module)`, which returns the same lines. `emit_module_source` writes `import_includes(module)` in its place. Its output is unchanged.
   - `emit_declarations` (line 415): the function branch as in Implementation. The static branch now passes `"static "` to `function_head` instead of prefixing it, which moves `static` after the attributes.[^prototype-attrs]
   - Add `emit_header_copies(CWriter &out, const Module &module)` as in Implementation and call it in `emit_module_header` between `emit_declarations` and the `#endif`.
   - Add `void emit_definition(CWriter &out, const Decl &decl)` as in Implementation. Use it in `emit_top_level_group` in place of both `emit_function_definition` calls (lines 457 and 475).
   - Check: `cove emit` of `tests/run/std_io/main.cove` (after step 7) writes `std__io.cove.h` with nine `__inline__` copies and `#include "std__libc__io.cove.h"` after the prototypes; `std__io.c` defines `int std__io__FILE__write(…)` without `inline`.
5. **Checker hooks** — [src/sema/check_internal.h](src/sema/check_internal.h), [src/sema/check.cpp](src/sema/check.cpp), [src/sema/check_expr.cpp](src/sema/check_expr.cpp).
   - Add `InlineCall` before `class Checker`, `check_inline_calls` to the public section after `check_module` (line 121), and the `check_inline.cpp` section with its two fields after the `check_results.cpp` section (line 214), as in Public API. `_function` becomes `Decl *`. Add `Decl::static_local` and `Decl::static_name` after `Decl::forced_copy`. Add `check_inline.cpp` (inlining) to the file comment at lines 11–14.
   - `check_definitions` (line 35): call `reject_inline_attribute(*group)` first. After `check_stmt(decl->body)`, call `check_inline_function(*decl)` when `decl->sym != nullptr && decl->sym->is_exported_inline()`, before `_function = nullptr`.
   - `check_stmt` (line 165): the window in Implementation.
   - `check_expr` (line 39): after `expr->sem = compute_type(expr);`, call `note_call(expr)` when `expr->kind == ExprKind::Call`.
   - `name_type` ([src/sema/check_expr.cpp:119](src/sema/check_expr.cpp#L119)): call `note_static_use(path)` first.
   - `check_types` (line 289): call `checker.check_inline_calls();` after the module loop.
6. **`check_inline.cpp`** — new [src/sema/check_inline.cpp](src/sema/check_inline.cpp), with a file comment like `check_results.cpp`'s ("Inlining: `[[inline]]` statements, the bodies copies are made of, and the calls that call copies (spec 7.5)").
   - `inline_statement(stmt)`: null without `find_attribute(stmt->attrs, "inline")`. For `StmtKind::Expr`, `Return`, `Destructure`, and `Decl` whose group is not a directive, return the attribute. Otherwise report at the attribute `'[[inline]]' applies to an expression statement, a declaration or a 'return' (spec 7.5)` and return null.
   - `reject_inline_attribute(group)`: when `find_attribute(group.attrs, "inline")` is found, report at it `'[[inline]]' marks a statement; mark the function 'inline' to let other modules inline its calls (spec 7.5)`.
   - `note_call`: as in Implementation.
   - `note_static_use(path)`: when `_function != nullptr`, `path.sym != nullptr`, `path.sym->is_static`, and the symbol is a `Function` or `Variable`, set `_function->static_name = Ident{path.spelling(), path.loc()}` unless its name is already set.
   - `note_static_local(stmt)`: when `_function != nullptr`, the statement is `StmtKind::Decl` of a `GroupKind::Declarations` group with declarators, `STORAGE_STATIC` is set, `STORAGE_CONSTEXPR` is not, and the object is not const, set `_function->static_local = decls.front()->name` unless already set. The object is const when `decl_type(decl)`, with `SemKind::Array` layers stripped through `base`, has `QUAL_CONST` in `quals`.
   - `copy_blocker`, `inline_refusal` and `check_inline_calls`: as in Implementation.
   - `check_inline_function(function)`: `CopyBlocker blocker = copy_blocker(function, true);` and, when `blocker.at` is not null, report at `blocker.at->loc` `'inline' function '<name>' is copied into the modules that call it, but <blocker.reason> (spec 7.5)`.
   - Check: `make` passes clang-tidy; `wc -l src/sema/check_inline.cpp` is about 156 lines (104 code lines).
7. **`std::io`** — [lib/std/io.cove](lib/std/io.cove): add `inline` after `[[discardable]]`, or at the start, on `write`, `write_line`, `putc`, `getc`, `read_line`, `flush`, `close`, `eof` and `error`. `printf` stays as it is. Add one line to the file comment: the methods but `printf` are `inline`, so their calls can be inlined (spec 7.5).
8. **Tests** — the files in the table below, with the content in Expected Behaviour.
9. **Docs** — as in Documentation Impact.
10. Check: `make && make test` passes; `git diff --stat -- src` minus comment and blank lines stays within 180 code lines.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/parse/ast.h` |
| Modify | `src/parse/ast.cpp` |
| Modify | `src/parse/parse_stmt.cpp` |
| Modify | `src/sema/symbols.h` |
| Modify | `src/sema/collect.cpp` |
| Modify | `src/sema/check_internal.h` |
| Modify | `src/sema/check.cpp` |
| Modify | `src/sema/check_expr.cpp` |
| Create | `src/sema/check_inline.cpp` |
| Modify | `src/backend/c_printer.h` |
| Modify | `src/backend/c_printer.cpp` |
| Modify | `src/backend/c_statements.cpp` |
| Modify | `src/backend/emit_c.cpp` |
| Modify | `lib/std/io.cove` |
| Modify | `lib/std/README.md` |
| Create | `tests/run/inlining/main.cove` |
| Create | `tests/run/inlining/calc.cove` |
| Create | `tests/run/inlining/ring.cove` |
| Create | `tests/run/inlining/expected.txt` |
| Create | `tests/diagnostics/inlining/main.cove` |
| Create | `tests/diagnostics/inlining/lib.cove` |
| Create | `tests/diagnostics/inlining/expected.txt` |
| Create | `tests/project/test_inlining.sh` |
| Modify | `docs/spec.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/build.md` |
| Modify | `CLAUDE.md` |
| Modify | `NOTES.md` |

---

## Expected Behaviour

### `tests/run/inlining` (single-file build, `-pedantic-errors -Werror`)

`calc.cove`:

```
// calc: inline functions and a method, functions that main's [[inline]] statements copy, and a cycle with ring.
import ring;

static int calls = 0;

inline int twice(int x) { return 2 * x; }

int add(int a, int b) { return a + b; }

(int, int) divide(int a, int b) { return a / b, a % b; }

/** Static, so its always-inline copy stays in calc's C file and may use the static calls. */
static int count() {
    calls++;

    return calls;
}

int counted() {
    [[inline]] return count() + count();
}

/** An inline body that calls into ring, whose inline body calls back into calc. */
inline int around(int x) { return ring::step(x) + 1; }

/** A copy may hold a const static local. */
int digit(int i) {
    static const char digits[] = "0123456789";

    return digits[i];
}

/** Compares with the original: a function's address is never its copy's. */
bool is_twice(int (*f)(int)) { return f == twice; }

struct Counter { int n; }

impl Counter {
    static Counter make() { return (Counter){ 0 }; }

    inline void bump(int by) { self.n += by; }

    int get() { return self.n; }
}
```

`ring.cove`:

```
// ring: imports calc, which imports ring back; each one's inline copies call the other's.
import calc;

inline int step(int x) { return calc::twice(x) + 1; }
```

`main.cove`:

```
// Inlining (spec 7.5): inline functions and [[inline]] statements, across modules.
import calc;
import std::io;

struct Wrapper { compose calc::Counter counter; }

trait Doubled { int doubled(); }

impl Doubled for calc::Counter {
    int doubled() { return 2 * self.get(); }
}

static int square(int x) { return x * x; }

int last() {
    [[inline]] return calc::twice(21);
}

int main() {
    int n = 0;
    [[inline]] n = calc::add(1, calc::twice(2));            // nested calls: both copied
    printf("%d %d\n", n, calc::twice(3));                    // twice is inline: its inline copy
    [[inline]] int q, int r = calc::divide(7, 2);           // a destructuring declaration
    [[inline]] int s = square(3);                            // a static function of this module
    printf("%d %d %d\n", q, r, s);

    calc::Counter c = calc::Counter::make();
    [[inline]] c.bump(2);                                    // a method
    Wrapper w = { .counter = calc::Counter::make() };
    [[inline]] w.bump(3);                                    // a promoted method
    [[inline]] calc::Counter z = calc::Counter::make();      // T::f()
    [[inline]] printf("%d %d %d %d\n", c.get(), w.get(), z.get(), Doubled::doubled(&c));  // printf stays a call
    [[inline]] stdout.write("write\n");                      // std::io's method
    stdout.write_line("line");                               // std::io's inline method: its inline copy
    printf("%d\n", calc::counted());
    [[inline]] printf("%c\n", calc::digit(7));
    printf("%d %d %d\n", calc::around(1), last(), calc::is_twice(calc::twice));

    return 0;
}
```

`expected.txt`:

```
5 6
3 1 9
2 3 0 4
write
line
3
7
4 42 1
```

The last `1` shows that `main`'s `calc::twice` and `calc`'s own `twice` are the same function, the original. The generated C must compile without diagnostics.

### `tests/diagnostics/inlining` (`cove emit`, must fail)

`lib.cove`:

```
import std::libc::varargs;

static int hidden = 1;

int sum(int count, ...) {
    va_list args;
    va_start(args, count);
    int total = 0;

    for (int i = 0; i < count; i++) {
        total += va_arg(args, int);
    }

    va_end(args);

    return total;
}

int tally() {
    static int calls = 0;
    calls++;

    return calls;
}

int peek() { return hidden; }

inline int fresh() {
    static int next = 0;

    return next++;
}

inline int secret() { return hidden; }

// A static name used only in an unevaluated operand or a macro argument still keeps the body out of the header.
#define TWICE(x) ((x) * 2)

inline int size() { return (int)sizeof(hidden); }

inline int kind() {
    typeof(hidden) value = 0;

    return value;
}

inline int doubled() { return TWICE(hidden); }
```

`main.cove`:

```
import lib;
import std::libc::string;

int prototype_only(int x);

int fact(int n) {
    [[inline]] return n <= 1 ? 1 : n * fact(n - 1);
}

[[inline]] int marked(int x) { return x; }

int main() {
    int n = 0;
    [[inline]] n = prototype_only(1);
    [[inline]] n = lib::sum(2, 1, 2);
    [[inline]] n = lib::tally();
    [[inline]] n = lib::peek();
    [[inline]] n = (int)strlen("abc");
    [[inline]] if (n > 0) { n = 1; }

    return n;
}
```

`expected.txt` holds exactly these diagnostics, in the order the compiler reports them. Write it from the compiler's output and check each line against this table:

| Where | Diagnostic |
|---|---|
| `lib.cove`, `next` in `fresh` | error: `'inline' function 'fresh' is copied into the modules that call it, but it defines the static local 'next' (spec 7.5)` |
| `lib.cove`, `hidden` in `secret` | error: `'inline' function 'secret' is copied into the modules that call it, but it uses 'hidden', which is static in its module (spec 7.5)` |
| `lib.cove`, `hidden` in `size` (`sizeof`) | error: `'inline' function 'size' is copied into the modules that call it, but it uses 'hidden', which is static in its module (spec 7.5)` |
| `lib.cove`, `hidden` in `kind` (`typeof`) | error: `'inline' function 'kind' is copied into the modules that call it, but it uses 'hidden', which is static in its module (spec 7.5)` |
| `lib.cove`, `hidden` in `doubled` (a macro argument) | error: `'inline' function 'doubled' is copied into the modules that call it, but it uses 'hidden', which is static in its module (spec 7.5)` |
| `main.cove`, `[[inline]]` before `int marked` | error: `'[[inline]]' marks a statement; mark the function 'inline' to let other modules inline its calls (spec 7.5)` |
| `main.cove`, `[[inline]]` before the `strlen` statement | error: `'[[inline]]' statement calls no Cove function (spec 7.5)` |
| `main.cove`, `[[inline]]` before `if` | error: `'[[inline]]' applies to an expression statement, a declaration or a 'return' (spec 7.5)` |
| `main.cove`, `fact` in `fact`'s body | error: `cannot inline 'fact()': a function cannot inline a call to itself (spec 7.5)` |
| `main.cove`, `prototype_only` | error: `cannot inline 'prototype_only()': Cove sees no body for it (spec 7.5)` |
| `main.cove`, `lib::sum` | error: `cannot inline 'lib::sum()': it takes a variable number of arguments (spec 7.5)` |
| `main.cove`, `lib::tally` | error: `cannot inline 'lib::tally()': it defines the static local 'calls' (spec 7.5)` |
| `lib.cove`, `calls` in `tally` | note: `'calls' is here` |
| `main.cove`, `lib::peek` | error: `cannot inline 'lib::peek()': it uses 'hidden', which is static in its module (spec 7.5)` |
| `lib.cove`, `hidden` in `peek` | note: `'hidden' is here` |

The `'inline' function` and `[[inline]]` statement errors come while each module's bodies are checked; the `cannot inline` errors come after every module, in the order the calls were checked. `callee_ident` names a call as written, so `lib::sum(…)` is `'lib::sum()'`.

### `tests/project/test_inlining.sh` (incremental builds)

```bash
source "$(dirname "$0")/lib.sh"

# Copies of calc's bodies live in calc's header, so editing a copied body compiles main again.
printf 'inline int twice(int x) { return 2 * x; }\nint add(int a, int b) { return a + b; }\nint other() { return 1; }\n' >source/calc.cove
printf 'import calc;\nimport c "stdio.h";\n\nint main() {\n    int n = 0;\n    [[inline]] n = calc::add(calc::twice(2), 1);\n    printf("%%d\\n", n);\n\n    return 0;\n}\n' >source/main.cove
prints 5 "$COVE" run
grep -q 'calc__add__always_inline__(calc__twice__always_inline__(2), 1)' build/debug/c/main.c
grep -q '^\[\[maybe_unused\]\] static inline int calc__twice__inline__(int x) {' build/debug/c/calc.cove.h
grep -q '^int calc__twice(int x) {' build/debug/c/calc.c

sed -i 's/2 \* x/3 * x/' source/calc.cove
test "$(rebuilt "$COVE" build)" = "$(printf 'calc.o\nmain.o')"
prints 7 "$COVE" run

sed -i 's/a + b/b + a/' source/calc.cove
test "$(rebuilt "$COVE" build)" = "$(printf 'calc.o\nmain.o')"

# other has no copy, so its body stays in calc.c and only calc compiles.
sed -i 's/return 1;/return 2;/' source/calc.cove
test "$(rebuilt "$COVE" build)" = calc.o

# The original keeps every specifier it was written with, so the C compiler still rejects one that C forbids on a
# function definition, inline or not.
for specifier in constexpr thread_local 'alignas(16)'; do
    printf '%s inline int twice(int x) { return 2 * x; }\nint add(int a, int b) { return a + b; }\n' "$specifier" >source/calc.cove
    fails "source/calc.cove:1:" "$COVE" build --cc cc
    [[ $stderr == *"C compiler 'cc' failed"* ]]
done
```

### Rules shown by example (unit-testable through the tests above)

| Input | Result |
|---|---|
| `[[inline]] x = f(strlen(s));`, `f` a Cove function with a body | `f` called through its always-inline copy; `strlen(s)` unchanged |
| `[[inline]] x = strlen(s);` | error: statement calls no Cove function |
| `static int bump() { hidden++; … }` and `[[inline]] bump();` in the same module | allowed: the copy is in the module's `.c` |
| exported `int peek() { return hidden; }` and `[[inline]] peek();` in the same module | error: its copy goes in the header |
| `[[inline]] n = fact(n - 1);` inside `fact` | error: a call to itself |
| `[[inline]] stdout.printf("%d", n);` | error: variadic |
| exported `inline int f() { static const int t[] = {1, 2}; return t[0]; }` | allowed: const |
| `int (*p)(int) = calc::twice;` with `twice` inline | `p` holds `calc__twice`, the original |

---

## Verification

- `make` (clang-tidy gate) and `make test`: the three new tests, `tests/run/std_io` with the now-`inline` methods, and every existing test.
- Generated C by hand: `build/debug_checked/cove emit tests/run/inlining/main.cove -d /tmp/x` and read `calc.cove.h`, `ring.cove.h`, `calc.c` and `main.c` against Architecture Decisions: copies after the includes, `calc__count__always_inline__` after `calc__count` in `calc.c`, `[[maybe_unused]] static int calc__count(void);` among the forward declarations.
- Compile that output with `gcc -std=c2x -O0 -Wall -Wextra -pedantic-errors -Werror` and the same with `clang-18`, then `nm main.o`: no `__always_inline__` symbol, which shows the forced copies were inlined at `-O0`.
- Budget: count added and removed code lines under `src/`, without comments and blank lines; the net stays at or under 180.

---

## Documentation Impact

- **`docs/spec.md`**:
  - New **7.5 Inlining** after 7.4 (before line 521). Contents, one bullet each: what `inline` does (a copy of the body in the module's header that every call calls; `&f` and C callers keep the one definition; a hint, see section 8; a `static inline` function needs no copy); what `[[inline]]` does (every call of a Cove function in the statement, nested calls, method calls, promoted methods, `T::f()`, `T::Tr::f()`, `Tr::m(p)`; the callee need not be `inline`; calls of C functions, macros and function pointers left alone); where it may appear (expression statement, block-scope declaration, destructuring declaration, `return`; an error elsewhere and on a statement that calls no Cove function); the errors (no body, variadic, the function itself); the body rules (no non-const `static` local; an exported function's body may not use its module's `static` names; a `static` function's copy may). Then a lowering example: `calc.cove` holding `inline int twice(int x) { return 2 * x; }` and `int add(int a, int b) { return a + b; }`, and in `main`, `[[inline]] n = calc::add(1, 2);` and `int m = calc::twice(3);`. It lowers to the `calc.cove.h` of Architecture Decisions, without its `#include "ring.cove.h"` line and `#line` directives, and to `n = calc__add__always_inline__(1, 2);` and `int m = calc__twice__inline__(3);` in `main.c`, with one sentence that copies are `static inline`, that `[[inline]]` copies carry `gnu::always_inline`, which gcc and clang honor at every optimization level, and that the copy names end in two underscores as generated names do (7.4).
  - 7.4, first bullet (line 505): add that a module's header also holds the copies of 7.5.
  - Section 8: add `- [ ] **Inline: hint or force:** `inline` on a function only makes its body visible to its callers (7.5), and the C compiler decides whether to inline a call. It could force inlining at every call instead, as `[[inline]]` does for the calls of one statement.`
- **`docs/tour.md`**:
  - Section 7, a bullet before **Calling Cove from C** (line 347): **Inlining across modules.** Each module compiles to its own C file, so a call into another module is a real call unless the C compiler sees the body. Mark a small function `inline` to let every caller's C compiler see it, or put `[[inline]]` before a statement to inline every Cove call in it, marked or not. Example (keep it compiling with `cove run`):

    ```
    import std::io;

    inline int twice(int x) { return 2 * x; }

    int main() {
        int n = 0;
        [[inline]] n = twice(twice(3));      // both calls inlined
        stdout.write_line("done");           // std::io's methods are inline
        printf("%d\n", n);
        return 0;
    }
    ```

    Then one sentence: `[[inline]]` reports a call it cannot inline, such as one of the variadic `stdout.printf`.
  - Cheat sheet (after line 422): `| `static inline` function in a header | `inline` on the function, in any module |` and `| `__attribute__((always_inline))` | `[[inline]]` before the calling statement |`.
- **`docs/build.md`** line 149: after "editing a function body recompiles only its module", add "unless the function is `inline` or an `[[inline]]` call names it: its copy is in its module's header (spec 7.5), so editing it recompiles every module that includes the header".
- **`lib/std/README.md`**, `std::io` (lines 51–80): a bullet saying every method but `printf` is `inline` (spec 7.5), so `stdout.write(s)` can cost what `fputs(s, stdout)` costs, and `[[inline]] stdout.write(s);` forces it. `printf` is variadic, so it stays an ordinary function and `[[inline]]` rejects it. Cost: each module that includes `std::io`'s header compiles nine small `static inline` functions, and at `-O0` emits a copy of each one it calls.
- **`CLAUDE.md`**:
  - Architecture 2 (Parser): `[[inline]]` before a block-scope declaration, or a destructuring declaration's first element, moves to `Stmt::attrs`.
  - Architecture 4 (Type checker): `src/sema/check_inline.cpp` (spec 7.5) records the calls of `[[inline]]` statements (`Checker::_inline_calls`) and what each body holds that a copy cannot (`Decl::static_local`, `Decl::static_name`), checks an exported `inline` function after its body and every `[[inline]]` call after all bodies, and records the copy a call calls in `Expr::inline_callee` and `Expr::always_inline` and the copies to emit in `Decl::forced_copy` and `Symbol::is_exported_inline()`.
  - Architecture 5 (Backend): copies `<C name>__inline__` (an exported `inline` function's) and `<C name>__always_inline__` (an `[[inline]]` callee's, `gnu::always_inline`) are `static inline` with `maybe_unused`; an exported function's go in its module's header after the headers of the module's imports, a `static` function's after it in its `.c`; the original stays in the `.c`, without `inline`.
  - Known gaps: a copy is printed in its module's header, so a macro the module's `.cove` file defines, or a header it `#include`s under `#if`, is missing there and the C compiler reports the name; a cycle of `[[inline]]` calls through several functions is reported by gcc ("function not inlinable") and compiled as ordinary calls by clang; `[[inline]]` anywhere but before a statement or a file-scope declaration (a parameter, a member, a `for` clause, before the `_` that starts a destructuring) is ignored, like a misplaced `[[discardable]]`; a `static` local whose type the frontend cannot see counts as modifiable; at `-O0` each module that calls an `inline` function compiles its own copy.
  - Decisions already made: the five user decisions above, dated 2026-11-18, and that Cove inlines nothing itself but emits `static inline` copies for the C compiler.
- **`NOTES.md`**: a feature-table row `Inlining: `inline` and `[[inline]]` | [inlining.md](plans/implemented/inlining.md) | not yet (`feature/inlining`)`, and the new spec 8 question in "What is left", item 3.

---

## Potential Challenges

- **A call checked before its statement's window opens.** `check_expr` is memoized, so a call typed early would never reach `note_call` inside the window. Statements own their expressions, so this should not happen; the run test's destructuring and declaration cases would show it.
- **`callee_ident` sits in `check_results.cpp`'s section of `check_internal.h`.** It is a `static` Checker member, so `check_inline.cpp` calls it as is; do not move it.
- **A forward declaration of a static original with C attributes.** Moving `static` after the attributes changes existing output; run `make test` after step 4 before going on.
- **Header include order in a cycle.** If a cycle test fails to compile, check that `emit_header_copies` writes the includes after every prototype, never before.

---

## Critical Files

- [src/backend/emit_c.cpp](src/backend/emit_c.cpp) — `emit_declarations`, `emit_module_header`, `emit_top_level_group`, `emit_module_source`: where copies and includes go.
- [src/backend/c_printer.cpp](src/backend/c_printer.cpp) — `call_text`, `receiver_text`, `storage_text`: the precedent for printing what the checker recorded.
- [src/backend/c_statements.cpp](src/backend/c_statements.cpp) — `emit_function_definition`, `emit_compound`.
- [src/sema/check.cpp](src/sema/check.cpp) — `check_definitions`, `check_stmt`, `called_function`, `check_types`.
- [src/sema/check_results.cpp](src/sema/check_results.cpp) — the shape of a feature file of the checker, and `callee_ident`.
- [src/sema/check_internal.h](src/sema/check_internal.h) — Checker members and the per-feature sections.
- [src/parse/parse_stmt.cpp](src/parse/parse_stmt.cpp) — `parse_block_item`, `parse_statement`, `check_destructuring_element`.
- [src/backend/cc.cpp](src/backend/cc.cpp) — `object_is_stale` and `input_digest`: why the header copies need no build code.
- [lib/std/io.cove](lib/std/io.cove) and [docs/spec.md](docs/spec.md) 7.4.

---

## Non-Goals

- **Forcing inlining for `inline` functions.** The user deferred hint versus force; it becomes a spec 8 question.
- **Cove inlining bodies itself.** The C compiler does it; Cove only places copies.
- **`[[inline]]` on blocks, `if`, loops and other compound statements.** An error for now, which can be relaxed later without breaking programs.
- **Detecting cycles of `[[inline]]` calls through several functions.** Left to the C compiler (known gap).
- **Inlining C functions, macros or calls through function pointers.** Cove sees no body; a C header's `static inline` functions are already visible to the C compiler.
- **`[[inline]]` before `_` that starts a destructuring declaration (`[[inline]] _, int e = f();`).** The parser does not reach the destructuring there; write the typed element first, or use a destructuring assignment.
- **Sharing one out-of-line copy between modules at `-O0`.** Every copy is `static`, so each calling module may emit one.

---

## Notes

[^incremental]: `compile_incrementally` ([src/backend/cc.cpp:293](src/backend/cc.cpp#L293)) compiles an object again when a file its `-MD` dependency file lists changed in content (`object_is_stale`, `input_digest`). A caller's `.c` includes the callee module's header, and the copies are printed there, so the `.d` already lists the file that changes. The same mechanism makes a change to a re-exported module's declarations recompile its importers (tests/project/test_reexports.sh). The project test checks the two copied cases and one uncopied one.

[^static-copies]: Two other placements were considered and rejected. (1) C's own model: an `inline` definition in the header plus a non-inline declaration in the module's `.c`, which gives one external definition. It works for plain bodies, but C23 6.7.4p3 forbids an inline definition with external linkage to reference any identifier with internal linkage, so a body calling a C header's `static inline` helper (common in C libraries, and in this repo's own test headers such as `tests/run/c_headers/vec.h`) is a constraint violation: gcc warns, and `-pedantic-errors` makes it an error. It also needed the always-inline copies to have external linkage and extern declarations of their own. (2) Copies printed into each calling module's `.c`: that needs a per-module list of copies closed over nested `[[inline]]` calls, plus the callee module's imports included into the caller. Static copies in the callee's header avoid both. The cost is that `-O0` builds compile a local copy in each module that calls one.

[^always-inline]: Checked on 2026-11-18 with gcc 13.3 and clang 18, `-std=c2x -pedantic-errors -Werror -Wall -Wextra`, at `-O0` and `-O2`, on hand-written output of this design (two modules in an import cycle, a hint copy, always-inline copies in a header and in a `.c`, a body calling a header's `static inline` function). Both compiled cleanly, and `nm` showed no always-inline copy left in the caller's object at `-O0`. Clang's call-site `[[clang::always_inline]]` statement attribute is ignored by gcc 13, which only warns, so it is not used.

[^maybe-unused]: Under `-Wall`, a `static` function whose every call became a call of its always-inline copy is "defined but not used" in gcc and clang, so its forward declaration gets `[[maybe_unused]]`. A copy referenced only in an unevaluated operand (`sizeof(f())`) triggers clang's `-Wunneeded-internal-declaration`, so every copy carries `maybe_unused` too. The tests compile without `-Wall`, so these attributes matter for users' builds.

[^drop-inline]: Since every call of an exported `inline` function calls its copy, the original's body calls copies, which are `static`. Clang warns (`-Wstatic-in-inline`, an error under `-Werror`) when a function written `inline` with external linkage uses a static function, even where the header's non-inline prototype makes it an external definition. Dropping `inline` from the printed original changes nothing else: the header's prototype has never carried `inline`, so the original has always been an external definition.

[^header-includes]: A header includes its imports' headers only when it holds copies, so a module without copies keeps today's headers and rebuild scope. Writing the includes after the prototypes keeps import cycles working: when `calc.cove.h` and `ring.cove.h` include each other, whichever is entered first has written all its prototypes before the other's copies, which may call them, are read. A copy declared in one header and defined later in another is fine, because each translation unit reads every header in full. The list is the one `emit_module_source` builds today (direct imports and the modules they re-export), extracted so both use it.

[^const-static]: C23 6.7.4 rules out "a definition of a modifiable object with static or thread storage duration" in an inline definition other units see. Constant lookup tables are a common pattern in small helpers, and a duplicated const object cannot change behaviour except through address comparison. Both compilers accept `static const` in such a function. clang 18 has no C23 `constexpr`, so the run test uses `static const`.

[^static-rule]: The rule does not depend on where the calls are. An exported function's copies are in its module's header, which other modules include, and they cannot name that module's `static` declarations, which are not in the header. Allowing the copy when every caller is in the same module would need a separate placement for that case, and would break as soon as a nested `[[inline]]` call pulled the body into another module.

[^recursion]: A direct `[[inline]] f(…)` inside `f` makes `f`'s always-inline copy call itself, which gcc rejects with "function not inlinable" and clang compiles as a plain call, so Cove reports it in three lines. A longer cycle (`f` forces `g`, `g` forces `f`) would need a graph walk over every forced call. Plain recursion inside a callee is fine: the copy's inner call is not marked, so it calls the copy of an `inline` function or the original.

[^statement-kinds]: Restricting `[[inline]]` to statements without sub-statements avoids deciding whether calls in an `if`'s branches or a loop's body count. Clang's documentation shows its statement attribute on expression statements and `return`. Allowing more later breaks no program.

[^decl-attr]: `inline` is Cove's own attribute and never reaches C, so moving it does not change any C meaning, and other attributes stay on the declaration. Without the move, `check_destructuring_element` would reject `[[inline]] int a, int b = f();` as an element with attributes, and the checker would have to look in two places.

[^c-callees]: Decision 5 read literally makes `[[inline]] x = f(strlen(s));` an error, because Cove sees no body for `strlen`; the user would have to split the statement. The plan skips C functions, macros and function pointers instead, and keeps an error for a statement with no Cove call, so the marker is never silently a no-op. A Cove function without a body is still an error. If the user prefers the literal reading, `note_call` records every call, C ones included, with `callee` null, and `check_inline_calls` reports "Cove sees no body for it" for those; the "calls no Cove function" error then goes away. Both versions are the same size.

[^prototype-attrs]: Today a static forward declaration is printed `static [[gnu::format(…)]] int f(…);`, with the attribute after `static`. In C23 an attribute after a declaration specifier appertains to the type, not the function. `function_head` writes every specifier after the attributes, which is the order `storage_text` already uses for definitions.

---

## Implementation Notes

The plan body above describes the code as implemented. These notes record where it first said otherwise and why it changed.

- **Size: 201 net code lines in `src/` against the 180 budget (+241 / -40, untracked files included, blank and comment lines excluded).** Audit round 1 measured 259. The user chose to simplify first and accept what remains (2026-11-19). Each simplification keeps every check and test, and the generated C for `tests/run/inlining` is byte for byte what it was before:
  - **Blockers on `Decl`.** The first draft kept a `BodyBlockers` struct per function in a `Checker::_body_blockers` map. They are now two fields on `Decl`, `static_local` and `static_name`, set while the body is checked. `Checker::_function` becomes `Decl *` so the checker can set them. Invariant: each field holds the first offending name of that function's own body, or is empty. Only `copy_blocker` reads them, and it runs after the body is checked (`check_inline_function`) or after every body (`check_inline_calls`).
  - **No out-parameters.** The first draft's `copy_blocker` and the reason chain in `check_inline_calls` filled a `reason` out-parameter.
    - `copy_blocker` is now a free function of `check_inline.cpp` that returns a `CopyBlocker`, the blocking `Ident` with its reason. Where a blocker is and why it blocks come from one place, so they cannot drift apart. An intermediate version told the two kinds apart by comparing a field's address in a separate `blocker_reason`.
    - `inline_refusal` returns the other three reasons.
    - `check_inline_calls` asks `copy_blocker` only when `inline_refusal` gave none, so the first-reason order holds.
  - **One emitter for every definition.** `emit_function_definition(out, function, head)` prints a head and a body, and replaces the first draft's `emit_inline_copy`.
    - The original's head is `storage_text(group, with_inline)`, then the result type and the declarator, as before. Invariant (audit round 2): the head prints every specifier the group was written with, so a storage class or `alignas` that C rejects on a function still reaches the C compiler. The one exception is `inline` on an exported `inline` function. `tests/project/test_inlining.sh` checks that `constexpr`, `thread_local` and `alignas(16)` on an `inline` function still fail the build at the C compiler.
    - A copy's head is `inline_copy_head`.
    - The first draft kept `prototype_text` with a specifiers parameter. It is now folded into `emit_declarations`, its only caller. A separate `header_copy_functions` list is now folded into `emit_header_copies`.
  - **Parser.** The first draft had a `take_inline_attribute` helper built on `std::ranges::stable_partition`. The parser now uses `find_attribute` and `std::erase_if`.
  - **`check_inline.cpp` length.** The first draft's check asked for under 150 lines. The file has 156, 104 of them code, because `CopyBlocker` carries each blocker's reason with it.
  - **Copy names.** They are literals in `inline_copy_name`, as `"__ret"` is in `results_struct_type`, instead of the `INLINE_COPY_SUFFIX` constants the first draft named.
- **`note_static_use` covers unevaluated and macro-argument positions.** Every name in a body is typed through `check_expr`, and `name_type` calls `note_static_use`. So a static variable used only in `sizeof(hidden)`, `typeof(hidden)` or a macro argument such as `TWICE(hidden)` is reported too. `tests/diagnostics/inlining` covers all three. A static name reached only through the body of a macro the `.cove` file defines is not seen. That case is the CLAUDE.md known gap about such macros.
