# Named Variadic Parameters — Implementation Plan

## Overview

Add named variadic parameters: `int log(const char *fmt, ...args)`. Inside the body, `args` is a `va_list` that Cove starts with `va_start` and ends with `va_end`, so the body passes it to `vprintf` or reads it with `va_arg`. Every such function also gets a **va_list variant**, a second C function that takes a `va_list` in place of `...` and holds the body. A call whose last argument is `...e`, as in `log(fmt, ...args)`, **forwards** the `va_list` `e` to that variant. Plain `...` keeps its C meaning. Today a forwarding function writes `va_list`/`va_start`/`va_end` by hand, as the `printf` method of [lib/std/io.cove:12](lib/std/io.cove#L12) does; that method becomes a one-line body.

The change touches the AST ([src/parse/ast.h](src/parse/ast.h)), the parser ([src/parse/parse_decl.cpp](src/parse/parse_decl.cpp), [src/parse/parser.cpp](src/parse/parser.cpp), [src/parse/parse_expr.cpp](src/parse/parse_expr.cpp)), name resolution ([src/sema/resolve.cpp](src/sema/resolve.cpp)), `Symbol::is_exported_inline` ([src/sema/collect.cpp:19](src/sema/collect.cpp#L19)), the type checker ([src/sema/check.cpp](src/sema/check.cpp), [src/sema/check_expr.cpp](src/sema/check_expr.cpp)) and the C backend ([src/backend/c_printer.cpp](src/backend/c_printer.cpp), [src/backend/emit_c.cpp](src/backend/emit_c.cpp)). The spec gets section 7.6 and one open question in section 8.

**Budget: `src/` grows by at most 110 lines of code and 200 lines in total** (insertions minus deletions from `git diff --numstat main -- src`; code lines are lines that are neither blank nor comments, braces included). The estimate is about 100 code lines: AST 8, parser 22, resolver 1, `collect.cpp` 1, checker 15, printer 27, emitter 28. Tests, docs and `lib/std/io.cove` are outside the budget.

**Start the branch from `main`.**

---

## Decisions Made by the User

1. Inside the body, `args` is an ordinary `va_list`; Cove does `va_start` and `va_end` (2026-11-19).
2. A variadic Cove function gets a `va_list` variant, so `args` can be forwarded to another Cove variadic function (2026-11-19).
3. Forwarding is `g(x, ...e)` as the last argument, `e` any `va_list`; forwarding to a C function, a function pointer or a plain-`...` function is an error (2026-11-19, the planner's recommendation).
4. Only functions with a named variadic parameter get a variant; plain `...` stays exactly C (2026-11-19).
5. No automatic `va_copy`: forwarding twice, or using `args` after forwarding, needs an explicit `va_copy`, as in C (2026-11-19).
6. Inlining is left out: `inline` makes no copy and `[[inline]]` rejects the calls; inlining forwarding calls becomes an open question in spec section 8 (2026-11-19).
7. The variant is named `<C name>__va__` (2026-11-19).

## Architecture Decisions

### A wrapper starts the `va_list`; the variant holds the body

A function `f` with a named variadic parameter lowers to two C functions:

| C function | Name | Parameters | Body |
|---|---|---|---|
| the function itself, the **wrapper** | `<C name>` | `f`'s, then `...` | generated: `va_list args; va_start(args, <last parameter>);`, a call of the variant with `f`'s parameters and `args`, `va_end(args);`, then the result |
| the **va_list variant** | `<C name>__va__` | `f`'s, then `va_list args` | `f`'s body, unchanged |

For `int say(const char *tag, const char *fmt, ...args)` in module `lib`:

```c
int lib__say(const char *tag, const char *fmt, ...) { va_list args; va_start(args, fmt); int cove_r__ = lib__say__va__(tag, fmt, args); va_end(args); return cove_r__; }
int lib__say__va__(const char *tag, const char *fmt, va_list args) {
    /* say's body */
}
```

Because the body is the variant's body, every `return` in it, `return a, b;` included, works as written.[^wrapper] The wrapper is one line, mapped by `#line` to the function's line.[^one-line] Its temporary `cove_r__` has `f`'s declared return type, printed as written, so the C has no `auto`.[^declared-type] A `void` function's wrapper calls the variant as a statement and returns nothing; the checker records which functions return `void` in `Decl::returns_void`.[^returns-void] With no parameter before `...args`, the wrapper writes `va_start(args, 0)`.[^va-start-zero]

The precedent is the inline copy of spec 7.5: a second C function made from one Cove function, named `<C name>__<suffix>__` (`inline_copy_name`, [src/backend/c_printer.cpp:359](src/backend/c_printer.cpp#L359)), whose head `function_head` prints under another name (`inline_copy_head`, [src/backend/c_printer.cpp:374](src/backend/c_printer.cpp#L374)), whose prototype `emit_declarations` writes after the original's ([src/backend/emit_c.cpp:406](src/backend/emit_c.cpp#L406)), and whose calls the checker records in an `Expr` field that `call_text` prints (`Expr::inline_callee`, [src/backend/c_printer.cpp:179](src/backend/c_printer.cpp#L179)). This feature diverges from it in two ways. The original's body is replaced by the wrapper, which no earlier feature does. And the variant has a different parameter list and attributes, which `va_variant_head` gets by passing `function_head` copies of the AST nodes it reads, changed.

### The variadic parameter is a `Param` on the function's `Type`

`Type::va_param` is a `Param` whose name is empty for plain `...`. The parser gives a named one the type `va_list` as written: a `TypeKind::Named` type with the one segment `va_list`, which name resolution never visits. It therefore prints as `va_list`, C's name, even where a Cove declaration named `va_list` exists, and the type checker types `args` as unknown.[^unknown-type] The body's scope declares `args` like the other parameters, with `LocalRef::param` pointing at `Type::va_param`.

`Decl::has_va_param()` is true for a function declarator with a named variadic parameter. Only a **definition** with one has a variant. In a declaration without a body, a trait's included, the name has no effect, as a parameter name in a prototype has none.

### Every parameter before `...args` must be named

The wrapper passes `f`'s parameters to the variant by name, so `...name` after an unnamed parameter is a parse error, wherever it appears:

```
int sum(int, ...args) { … }   // error: a function with a named variadic parameter names every parameter before it, which it passes on (spec 7.6)
```

`self` is always named.

### Forwarding: `...e` as the last argument, `e` any `va_list`

A call whose last argument is written `...e` calls the callee's va_list variant with `e` in place of the variable arguments:

| Cove | C |
|---|---|
| `say(tag, fmt, ...args)` | `lib__say__va__(tag, fmt, args)` |
| `stdout.printf(fmt, ...args)` | `std__io__FILE__printf__va__(stdout, fmt, args)` |
| `self.tell(fmt, ...copy)` | `lib__Counter__lib__Teller__tell__va__(self, fmt, copy)` |
| `Teller::tell(self, fmt, ...args)` | `lib__Counter__lib__Teller__tell__va__(self, fmt, args)` |

`e` is any assignment expression. It need not be the caller's own named variadic parameter: a copy made with `va_copy`, or a `va_list` that a function with plain `...` started itself, forwards too.[^any-va-list] The callee must be a Cove function whose definition has a named variadic parameter, in any call form (spec 3.4): `f()`, `m::f()`, `x.m()`, a promoted method, `T::f()`, `T::Tr::f()` or `Tr::m(p)`. Anything else is an error at the callee:

```
'...' forwards a va_list only to a Cove function defined with a named variadic parameter, such as 'int log(const char *fmt, ...args)' (spec 7.6)
```

That covers a function with plain `...`, a C function, a macro and a function pointer. `...e` anywhere but last is the parse error `expected ')' to close the argument list`. The parser marks the call (`Expr::forwards_va`); `Checker::check_forwarding` checks the callee and records it in `Expr::va_callee`, which `call_text` prints as the variant's name. The C compiler checks the argument count and that `e` is a `va_list`, as for any call.

### Forwarding passes the `va_list` itself, with no copy

Forwarding passes `e` as C passes a `va_list` to `vprintf`. Once the callee has read from it, `e` may only be ended (C23 7.16), so the caller must not read `args` again or forward it a second time. To forward the same arguments twice, the caller forwards a copy first:

```
va_list copy;
va_copy(copy, args);
int once = sum(count, ...copy);
va_end(copy);

return once + sum(count, ...args);
```

Cove inserts no `va_copy`.[^no-copy]

### Only functions with a named variadic parameter get a variant

A function with plain `...` keeps C's meaning: its body calls `va_start` itself, it has no variant, and forwarding to it is an error.[^plain-no-variant]

### The variant's attributes are adjusted for a `va_list`

The variant gets the function's C attributes, on the group and on the declarator, with three changes (`va_variant_attributes`):

| On the function | On the variant | Why |
|---|---|---|
| `[[gnu::format(printf, 2, 3)]]` | `[[gnu::format(printf, 2, 0)]]` | 0 is the form for a function that takes a `va_list`; 3 is an error on a function without `...` |
| `[[deprecated(…)]]` | dropped | the wrapper calls the variant, so gcc would warn in every wrapper |
| `[[gnu::sentinel]]` | dropped | an error on a function without `...` |
| `[[noreturn]]`, `[[gnu::nonnull(1)]]`, anything else | unchanged | |

The match is by attribute name, whatever the prefix.[^attributes] The variant's specifiers are `static` for a `static` function and nothing otherwise; it drops `inline`, which is only a hint.

### A module with such a function includes `<stdarg.h>`

`emit_declarations` writes `#include <stdarg.h>` before the first function with a named variadic parameter it declares: in the module's header for an exported function, in its `.c` for a `static` one. The wrapper needs `va_start` and `va_end`, and the variant's prototype needs `va_list`.[^stdarg-include] A module still imports `stdarg.h` (`import std::libc::varargs;`) to use `va_arg` or `va_copy` itself, as for any header (spec 2.4).

### Calls, must-use, multiple return values, pointers and C callers need nothing new

- A call without `...e` calls the wrapper, an ordinary C variadic function, so `int (*p)(int, ...) = sum;` and C callers work unchanged. C code may also call the variant with its own `va_list`.
- A forwarding call is a call of the function, so must-use (spec 6.1) and `[[discardable]]` apply as for any call: `warn_unused_result` already finds the callee through `called_function`.
- A function with a return type list (spec 6.2) returns its results struct `<C name>__ret` from both the wrapper and the variant, and forwarding calls appear where spec 6.4 allows: `return first_two(count, ...args);` and `int a, int b = first_two(count, ...args);` lower through `call_text`.
- A `static` function's wrapper prototype gets `[[maybe_unused]]`, since forwarding calls may leave the wrapper with no call, as `[[inline]]` calls may leave a static original ([src/backend/emit_c.cpp:417](src/backend/emit_c.cpp#L417)).

### `inline` makes no copy, and `[[inline]]` rejects the calls

`Symbol::is_exported_inline()` is false for a function with a named variadic parameter, so `inline` on one makes no copy and its calls call the wrapper or the variant. C compilers do not inline a function that calls `va_start`, so a copy of the wrapper would gain nothing.[^inline-none] `[[inline]]` on a call of such a function, forwarding or not, keeps today's error from `inline_refusal` ([src/sema/check_inline.cpp:49](src/sema/check_inline.cpp#L49)): `cannot inline 'sum()': it takes a variable number of arguments (spec 7.5)`. Inlining forwarding calls through a copy of the variant becomes an open question in spec section 8.

---

## Public API

AST ([src/parse/ast.h](src/parse/ast.h)):

```cpp
struct Type {
    // Function
    std::vector<Param> params;
    bool variadic = false;
    /** Function: the named variadic parameter `...args`, of type `va_list` as written (spec 7.6); its name is empty for plain `...`. */
    Param va_param;
    // …
};

struct Decl {
    // …
    /** Type checking, for a function definition: true if it returns void, so a wrapper of its va_list variant returns nothing (spec 7.6). */
    bool returns_void = false;

    /** True for a function declared with a named variadic parameter, `...args`; a definition then has a va_list variant (spec 7.6). */
    bool has_va_param() const;
};

struct Expr {
    // …
    /** Parser: for a call, its last argument was written `...e`, forwarding the va_list e (spec 7.6). */
    bool forwards_va = false;

    /** Type checking: for a forwarding call, the function whose va_list variant it calls (spec 7.6). */
    const Symbol *va_callee = nullptr;
};
```

Parser ([src/parse/parser_internal.h](src/parse/parser_internal.h)):

```cpp
void parse_va_param(Type *function);
```

Checker ([src/sema/check_internal.h](src/sema/check_internal.h), in the `check_expr.cpp` group after `function_result`):

```cpp
static void check_forwarding(Expr *call);
```

Printer ([src/backend/c_printer.h](src/backend/c_printer.h), after `inline_copy_head`):

```cpp
/** The name of a function's va_list variant, `<C name>__va__` (spec 7.6). */
std::string va_variant_name(const Symbol &function);

/**
 * The head of `function`'s va_list variant (spec 7.6): its head under va_variant_name, with `va_list <name>` in place
 * of `...` and the attributes adjusted for a va_list.
 */
std::string va_variant_head(const Decl &function, std::string_view specifiers);
```

---

## Internal Structure

`Parser::parse_va_param` ([src/parse/parse_decl.cpp](src/parse/parse_decl.cpp), after `parse_parameter_list`), called when an identifier follows `...`:

```cpp
/**
 * The name after `...` in a parameter list: a named variadic parameter, a va_list in the body (spec 7.6). Its type is
 * `va_list` as written, which name resolution leaves alone, so it prints as C's name. The wrapper passes the
 * parameters before it on by name, so they must all have one.
 */
void Parser::parse_va_param(Type *function) {
    Param &param = function->va_param;
    param.name = expect_declared_name("a parameter name");
    param.type = _ast.make<Type>(TypeKind::Named, param.name.loc);
    param.type->name.segments.push_back(Ident{"va_list", param.name.loc});

    for (const Param &fixed : function->params) {
        if (fixed.name.name.empty()) {
            fatal(param.name.loc, "a function with a named variadic parameter names every parameter before it, which "
                                  "it passes on (spec 7.6)");
        }
    }
}
```

`Checker::check_forwarding` ([src/sema/check_expr.cpp](src/sema/check_expr.cpp), after `function_result`):

```cpp
/**
 * Check a call whose last argument forwards a va_list, `say(fmt, ...args)`: its callee must be a Cove function defined
 * with a named variadic parameter, whose va_list variant the call then calls (spec 7.6).
 */
void Checker::check_forwarding(Expr *call) {
    if (!call->forwards_va) {
        return;
    }

    const Symbol *callee = called_function(call);

    if (callee != nullptr && callee->definition != nullptr && callee->definition->has_va_param()) {
        call->va_callee = callee;

        return;
    }

    error(callee_ident(call).loc, "'...' forwards a va_list only to a Cove function defined with a named variadic "
                                  "parameter, such as 'int log(const char *fmt, ...args)' (spec 7.6)");
}
```

The printer's variant head ([src/backend/c_printer.cpp](src/backend/c_printer.cpp)). `va_variant_attributes` goes in the anonymous namespace before `va_variant_name`; attribute arguments are stored as their tokens joined by spaces (`printf , 2 , 3`, `Parser::parse_attribute`), so the last argument starts after the last `,`:

```cpp
/**
 * A function's C attributes as its va_list variant gets them (spec 7.6): `format(printf, 2, 3)` becomes
 * `format(printf, 2, 0)`, the form for a function that takes a va_list, and `deprecated` and `sentinel` are dropped,
 * since the wrapper calls the variant and the variant has no `...`.
 */
Attributes va_variant_attributes(Attributes attrs) {
    std::erase_if(attrs, [](const Attribute &attr) { return attr.name == "deprecated" || attr.name == "sentinel"; });

    for (Attribute &attr : attrs) {
        size_t comma = attr.args.rfind(',');

        if (attr.name == "format" && comma != std::string::npos) {
            attr.args = attr.args.substr(0, comma + 1) + " 0";
        }
    }

    return attrs;
}

std::string va_variant_name(const Symbol &function) {
    // Generated names end in two underscores after a letter, which no Cove name or mangled symbol can (spec 7.4).
    return function.c_name + "__va__";
}

std::string va_variant_head(const Decl &function, std::string_view specifiers) {
    // function_head reads the group's attributes and the function's own parameter list, so it gets changed copies.
    DeclGroup group = *function.group;
    group.attrs = va_variant_attributes(group.attrs);
    Type type = *function.type;
    type.variadic = false;
    type.params.push_back(type.va_param);
    Decl variant = function;
    variant.group = &group;
    variant.type = &type;
    variant.attrs = va_variant_attributes(function.attrs);

    return function_head(variant, specifiers, va_variant_name(*function.sym));
}
```

The copies are shallow and live only for the call. `function_base_text(variant)` still names the original's results struct, because `variant.sym` is the original's symbol.

The wrapper ([src/backend/emit_c.cpp](src/backend/emit_c.cpp), in the anonymous namespace before `emit_definition`):

```cpp
/**
 * Emit a function with a named variadic parameter under `head` as the wrapper of its va_list variant (spec 7.6): it
 * starts the va_list, calls the variant with its parameters and the va_list, ends the va_list and returns the
 * variant's result. The wrapper is one line, so `#line` maps all of it to the function.
 */
void emit_va_wrapper(CWriter &out, const Decl &function, const std::string &head) {
    const Type &type = *function.type;
    const std::string &args = type.va_param.name.name;
    std::string call = va_variant_name(*function.sym) + "(";

    for (const Param &param : type.params) {
        call += param.name.name + ", ";
    }

    call += args + ")";

    // C23 reads only va_start's first argument (7.16.1.4); naming the last parameter also suits older compilers.
    std::string last = type.params.empty() ? "0" : type.params.back().name.name;
    std::string start = "va_list " + args + "; va_start(" + args + ", " + last + "); ";
    std::string end = "va_end(" + args + ");";
    std::string result = function_base_text(function) + " " + declarator_text(type.base, "cove_r__");
    std::string body = function.returns_void ? call + "; " + end : result + " = " + call + "; " + end + " return cove_r__;";
    out.sync(function.group->loc);
    out.write(head + " { " + start + body + " }\n");
}
```

`declarator_text(type.base, "cove_r__")` prints the return type's own declarator layers, so `char *f(…)` gives `char *cove_r__` and a function returning a pointer to a function gives `int (*cove_r__)(int)`. For a return type list, `function_base_text` gives `struct <C name>__ret`. If `emit_va_wrapper` grows past what clang-tidy accepts, split the `body` computation into a helper `va_wrapper_body`.

---

## Ordered Implementation Steps

1. **AST** ([src/parse/ast.h](src/parse/ast.h), [src/parse/ast.cpp](src/parse/ast.cpp)). Add `Type::va_param` after `Type::variadic` ([src/parse/ast.h:215](src/parse/ast.h#L215)); `Decl::returns_void` after `Decl::forced_copy` ([src/parse/ast.h:280](src/parse/ast.h#L280)); `Decl::has_va_param()` after `Decl::is_function()` ([src/parse/ast.h:288](src/parse/ast.h#L288)); `Expr::forwards_va` and `Expr::va_callee` after `Expr::always_inline` ([src/parse/ast.h:488](src/parse/ast.h#L488)); all with the doc comments of `## Public API`. Define `has_va_param` after `Decl::is_function` ([src/parse/ast.cpp:113](src/parse/ast.cpp#L113)):

   ```cpp
   bool Decl::has_va_param() const {
       return is_function() && !type->va_param.name.name.empty();
   }
   ```

   Check: `make` builds.

2. **Parameter list** ([src/parse/parse_decl.cpp:1028](src/parse/parse_decl.cpp#L1028)). In `parse_parameter_list`, after `function->variadic = true;`, add `if (at_identifier()) { parse_va_param(function); }` (braced, with blank lines per the conventions), then the existing `break`. Add `parse_va_param` after `parse_parameter_list` as in `## Internal Structure`, and declare it after `parse_parameter_list` in [src/parse/parser_internal.h:159](src/parse/parser_internal.h#L159). Check: `int f(const char *fmt, ...args);` parses, and `int f(int, ...args) {}` reports the error.

3. **Body scope in the parser** ([src/parse/parser.cpp:110](src/parse/parser.cpp#L110)). In `parse_function_body`, after the loop that declares the parameters, add:

   ```cpp
   if (function->has_va_param()) {
       declare(function->type->va_param.name.name, false);
   }
   ```

   so `args` is a value name in the body even where a typedef of that name exists.

4. **Forwarding argument** ([src/parse/parse_expr.cpp:265](src/parse/parse_expr.cpp#L265)). Change the argument loop of `parse_postfix_tail` to:

   ```cpp
   while (!at(")")) {
       // `...e` forwards the va_list e, and ends the list (spec 7.6).
       call->forwards_va = accept("...");
       call->args.push_back(call->forwards_va ? parse_assignment() : parse_call_argument());

       if (call->forwards_va || !accept(",")) {
           break;
       }
   }
   ```

   Check: `f(x, ...args)` parses; `f(...args, x)` fails with `expected ')' to close the argument list`.

5. **Resolution** ([src/sema/resolve.cpp:114](src/sema/resolve.cpp#L114)). In `resolve_function_body`, after the loop over `function->type->params`, add `declare_local(function->type->va_param.name, LocalRef{.param = &function->type->va_param});`. `declare_local` skips an empty name, so plain `...` needs no test. Do not resolve `va_param.type`.

6. **No inline copy** ([src/sema/collect.cpp:19](src/sema/collect.cpp#L19)). Append `&& !definition->has_va_param()` to `Symbol::is_exported_inline`, and extend its doc comment in [src/sema/symbols.h:61](src/sema/symbols.h#L61): "…its calls call (spec 7.5); never one with a named variadic parameter, which C compilers do not inline (spec 7.6)." Check: `grep -n has_va_param src/sema/collect.cpp` shows the one use.

7. **Checker** ([src/sema/check.cpp:41](src/sema/check.cpp#L41), [src/sema/check_expr.cpp:41](src/sema/check_expr.cpp#L41)).
   - In `check_definitions`, after `_function = decl;`, add `decl->returns_void = is_void(decl_type(decl)->base);`. `decl_type` of a function is a `SemKind::Function` type, whose `base` is the result.
   - Add `check_forwarding` after `function_result` in `check_expr.cpp`, as in `## Internal Structure`, and declare it in [src/sema/check_internal.h:161](src/sema/check_internal.h#L161), after `function_result`.
   - In `Checker::check_expr`, call `check_forwarding(expr);` right after `note_call(expr);`. It runs after `compute_type`, so `Expr::method` is already set for method and trait calls.

   Check: the diagnostics test of step 11 gives its expected lines.

8. **Printer** ([src/backend/c_printer.cpp](src/backend/c_printer.cpp), [src/backend/c_printer.h](src/backend/c_printer.h)). Add `va_variant_attributes` (anonymous namespace), `va_variant_name` and `va_variant_head` after `inline_copy_head` ([src/backend/c_printer.cpp:374](src/backend/c_printer.cpp#L374)), as in `## Internal Structure`; declare the two public ones after `inline_copy_head` in [src/backend/c_printer.h:78](src/backend/c_printer.h#L78). In `call_text` ([src/backend/c_printer.cpp:179](src/backend/c_printer.cpp#L179)), make the callee the variant for a forwarding call:

   ```cpp
   std::string callee = expr->va_callee != nullptr   ? va_variant_name(*expr->va_callee)
                        : expr->method != nullptr ? expr->method->c_name
                                                  : expr_text(expr->lhs);
   ```

   The receiver and the arguments print as before. `inline_callee` is never set on a forwarding call (step 6 and `inline_refusal`), so the copy branch needs no change.

9. **Emitter** ([src/backend/emit_c.cpp](src/backend/emit_c.cpp)).
   - In `emit_declarations` ([src/backend/emit_c.cpp:406](src/backend/emit_c.cpp#L406)), declare `bool stdarg_included = false;` before the loop. In the function branch, compute `bool va = definition != nullptr && definition->has_va_param();`. Before the line that writes `results` and the prototype, write `#include <stdarg.h>\n` if `va && !stdarg_included`, then set `stdarg_included` if `va`. Change `unused` to `statics && (forced || va)`, and extend its trailing comment: "a static original may lose every call, to copies or to its va_list variant". After the prototype, if `va`, write `va_variant_head(*definition, statics ? "static " : "") + ";\n"`.
   - Add `emit_va_wrapper` before `emit_definition`, as in `## Internal Structure`.
   - In `emit_definition` ([src/backend/emit_c.cpp:496](src/backend/emit_c.cpp#L496)), after `head` is computed and before `emit_function_definition(out, decl, head);`:

     ```cpp
     if (decl.has_va_param()) {
         emit_va_wrapper(out, decl, head);
         emit_function_definition(out, decl, va_variant_head(decl, decl.sym->is_static ? "static " : ""));

         return;  // no copies: is_exported_inline is false, and [[inline]] refuses a variadic callee
     }
     ```

     Use `decl.sym->is_static`, not the group's storage: `static` in an impl means "no self" (spec 3.1), and the parser clears it there.
   - Update `emit_definition`'s doc comment: "Emit a function definition: a wrapper and its va_list variant for a named variadic parameter (spec 7.6), else the function followed by its always-inline copy…".

   Check: `build/debug_checked/cove emit tests/run/named_varargs/main.cove -d "$tmp"` (step 11), then `grep -c 'include <stdarg.h>' "$tmp/lib.cove.h"` prints 1, and `grep -n 'say__va__' "$tmp/lib.cove.h"` shows `[[gnu::format(printf , 2 , 0)]] int lib__say__va__(const char *tag, const char *fmt, va_list args);`.

10. **`std::io`** ([lib/std/io.cove](lib/std/io.cove)). Delete line 4, `import std::libc::varargs;    // va_list for printf; not re-exported`. Replace `printf` with:

    ```
    /**
     * fprintf on this stream of format and the arguments after it: the number of characters written, or a negative
     * value on error. The indexes in gnu::format count the hidden self as parameter 1, so the format is 2 and its
     * arguments start at 3. A function with a named variadic parameter forwards its own arguments with
     * `stdout.printf(format, ...args)` (spec 7.6).
     */
    [[discardable, gnu::format(printf, 2, 3)]] int printf(const char *format, ...args) {
        return vfprintf(self, format, args);
    }
    ```

    Check: `make test` still passes `run/std_io` and `diagnostics/std_io_must_use`.

11. **Tests.** Add the files of `## Expected Behaviour`: `tests/run/named_varargs/` (`main.cove`, `lib.cove`, `expected.txt`), `tests/diagnostics/named_varargs/` (`main.cove`, `expected.txt`), `tests/errors/named_varargs_unnamed_param/` and `tests/errors/forward_not_last/` (`main.cove`, `expect`). Check: `make test` passes. Also run the run test with stricter warnings, which check `[[maybe_unused]]` and the `format` rewrite: `build/debug_checked/cove run tests/run/named_varargs/main.cove --cflag -pedantic-errors --cflag -Werror --cflag -Wall --cflag -Wextra --cflag -Wformat=2`, with `--cc gcc` and `--cc clang` (or the option `cove help` gives for the C compiler).

12. **Docs.** Make the edits of `## Documentation Impact`.

13. **Build, test, budget.** `make` (clang-tidy clean), `make test`, `make PROFILE=release`. Then `git diff --numstat main -- src`: insertions minus deletions at most 200, and at most 110 of the added lines code.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/parse/ast.h` |
| Modify | `src/parse/ast.cpp` |
| Modify | `src/parse/parser_internal.h` |
| Modify | `src/parse/parse_decl.cpp` |
| Modify | `src/parse/parser.cpp` |
| Modify | `src/parse/parse_expr.cpp` |
| Modify | `src/sema/resolve.cpp` |
| Modify | `src/sema/collect.cpp` |
| Modify | `src/sema/symbols.h` |
| Modify | `src/sema/check.cpp` |
| Modify | `src/sema/check_expr.cpp` |
| Modify | `src/sema/check_internal.h` |
| Modify | `src/backend/c_printer.h` |
| Modify | `src/backend/c_printer.cpp` |
| Modify | `src/backend/emit_c.cpp` |
| Modify | `lib/std/io.cove` |
| Modify | `lib/std/README.md` |
| Modify | `docs/spec.md` |
| Modify | `docs/tour.md` |
| Modify | `CLAUDE.md` |
| Modify | `NOTES.md` |
| Create | `tests/run/named_varargs/main.cove` |
| Create | `tests/run/named_varargs/lib.cove` |
| Create | `tests/run/named_varargs/expected.txt` |
| Create | `tests/diagnostics/named_varargs/main.cove` |
| Create | `tests/diagnostics/named_varargs/expected.txt` |
| Create | `tests/errors/named_varargs_unnamed_param/main.cove` |
| Create | `tests/errors/named_varargs_unnamed_param/expect` |
| Create | `tests/errors/forward_not_last/main.cove` |
| Create | `tests/errors/forward_not_last/expect` |

---

## Expected Behaviour

### Lowering

| Cove (module `lib`) | Generated C |
|---|---|
| `[[gnu::format(printf, 2, 3)]] int say(const char *tag, const char *fmt, ...args) { … }` | header: `#include <stdarg.h>`, `[[gnu::format(printf , 2 , 3)]] int lib__say(const char *tag, const char *fmt, ...);`, `[[gnu::format(printf , 2 , 0)]] int lib__say__va__(const char *tag, const char *fmt, va_list args);` |
| the same function's definition | `.c`: `[[gnu::format(printf , 2 , 3)]] int lib__say(const char *tag, const char *fmt, ...) { va_list args; va_start(args, fmt); int cove_r__ = lib__say__va__(tag, fmt, args); va_end(args); return cove_r__; }`, then `[[gnu::format(printf , 2 , 0)]] int lib__say__va__(const char *tag, const char *fmt, va_list args) {` and the body |
| `void show(const char *fmt, ...args)` | wrapper body `va_list args; va_start(args, fmt); main__show__va__(fmt, args); va_end(args);` |
| `int first(...args)` | `int lib__first(...) { va_list args; va_start(args, 0); int cove_r__ = lib__first__va__(args); va_end(args); return cove_r__; }` |
| `(int, int) first_two(int count, ...args)` | `struct lib__first_two__ret cove_r__ = lib__first_two__va__(count, args);` in the wrapper; both return `struct lib__first_two__ret` |
| `static int twice_sum(int count, ...args)` | `.c`: `[[maybe_unused]] static int lib__twice_sum(int count, ...);` and `static int lib__twice_sum__va__(int count, va_list args);` |
| `[[deprecated("use say")]] int old_say(…, ...args)` | `deprecated` on `lib__old_say` only |
| `[[gnu::sentinel]] void list(const char *head, ...args)` | `sentinel` on `lib__list` only |
| `inline int sum(int count, ...args)` | no `lib__sum__inline__`; `inline int lib__sum(int count, ...) {…}` in the `.c` |
| `return first_two(count, ...args);` | `{ auto cove_r__ = lib__first_two__va__(count, args); return (struct lib__pair__ret){ cove_r__._0, cove_r__._1 }; }` |
| `int (*sum_of)(int, ...) = lib::sum;` | `int (*sum_of)(int, ...) = lib__sum;`, the wrapper |

### Run test: `tests/run/named_varargs/`

`lib.cove`:

```
// Named variadic parameters (spec 7.6) in an imported module: va_arg, va_copy, forwarding to a static function,
// multiple return values, attributes the va_list variant adjusts, a method and a trait.
import c "stdio.h";
import c "stdarg.h";

/** "[tag] ", then vprintf of fmt and the arguments after it. */
[[gnu::format(printf, 2, 3)]] int say(const char *tag, const char *fmt, ...args) {
    printf("[%s] ", tag);

    return vprintf(fmt, args);
}

/** Never called: deprecated stays off its va_list variant, which its wrapper calls. */
[[deprecated("use say"), gnu::format(printf, 1, 2)]] int old_say(const char *fmt, ...args) {
    return vprintf(fmt, args);
}

/** The sum of the count ints after count; `inline` makes no copy of it. */
inline int sum(int count, ...args) {
    int total = 0;

    for (int i = 0; i < count; i++) {
        total += va_arg(args, int);
    }

    return total;
}

/** The first int, with no parameter before the variable arguments (C23). */
int first(...args) { return va_arg(args, int); }

/** The sum twice: from a copy of args, then from args. Static, and called only by forwarding. */
static int twice_sum(int count, ...args) {
    va_list copy;
    va_copy(copy, args);
    int once = sum(count, ...copy);
    va_end(copy);

    return once + sum(count, ...args);
}

/** twice_sum of the same arguments. */
int doubled(int count, ...args) { return twice_sum(count, ...args); }

/** The first two ints after count, or 0, 0 when there are fewer. */
(int, int) first_two(int count, ...args) {
    if (count < 2) {
        return 0, 0;
    }

    int a = va_arg(args, int);

    return a, va_arg(args, int);
}

/** first_two of the same arguments, forwarded by `return`. */
(int, int) pair(int count, ...args) { return first_two(count, ...args); }

/** Print the strings up to the null pointer that ends them, each followed by ';'. */
[[gnu::sentinel]] void list(const char *head, ...args) {
    for (const char *s = head; s != nullptr; s = va_arg(args, const char *)) {
        printf("%s;", s);
    }

    printf("\n");
}

struct Counter { int n; }

trait Teller {
    int tell(const char *fmt, ...args);    // the name has no effect in a declaration
}

impl Teller for Counter {
    [[gnu::format(printf, 2, 3)]] int tell(const char *fmt, ...args) {
        self.n++;

        return vprintf(fmt, args);
    }
}

impl Counter {
    /** tell twice, as a method call and through the trait, the first from a copy of args. */
    [[discardable, gnu::format(printf, 2, 3)]] int tell_twice(const char *fmt, ...args) {
        va_list copy;
        va_copy(copy, args);
        int written = self.tell(fmt, ...copy);
        va_end(copy);

        return written + Teller::tell(self, fmt, ...args);
    }
}
```

`main.cove`:

```
// Named variadic parameters (spec 7.6): forwarding across modules, to methods and to std::io's printf, a void
// function, multiple return values and a function pointer, with the generated C under -pedantic-errors -Werror.
import lib;
import std::io;

/** printf with a prefix: args holds the arguments after fmt. */
[[gnu::format(printf, 2, 3)]] int tagged(const char *tag, const char *fmt, ...args) {
    stdout.printf("[%s] ", tag);

    return stdout.printf(fmt, ...args);    // forwards args to std::io's printf
}

/** vprintf of fmt and the arguments after it: a void function, whose wrapper returns nothing. */
[[gnu::format(printf, 1, 2)]] void show(const char *fmt, ...args) { (void)vprintf(fmt, args); }

int main() {
    (void)tagged("main", "%d %s\n", 1, "x");
    (void)lib::say("lib", "%d\n", 2);
    printf("%d\n", lib::sum(3, 1, 2, 3));
    printf("%d\n", lib::doubled(2, 5, 6));
    printf("%d\n", lib::first(7));

    int a, int b = lib::first_two(2, 8, 9);
    int c, int d = lib::pair(2, 10, 11);
    printf("%d %d %d %d\n", a, b, c, d);

    lib::list("x", "y", nullptr);

    int (*sum_of)(int, ...) = lib::sum;    // the function itself, an ordinary C variadic function
    printf("%d\n", sum_of(2, 20, 22));

    lib::Counter counter = { 0 };
    (void)counter.tell("%s\n", "tell");
    counter.tell_twice("%s|", "twice");
    printf("\n%d\n", counter.n);

    show("%s\n", "show");

    return 0;
}
```

`expected.txt`:

```
[main] 1 x
[lib] 2
6
22
7
8 9 10 11
x;y;
42
tell
twice|twice|
3
show
```

The test compiles its generated C under `-pedantic-errors -Werror` (`tests/run.sh`), which fails if the variant kept `format(…, 3)` or `sentinel`, or if a wrapper called a `deprecated` variant. Step 11's run with `-Wall -Wextra -Wformat=2` also fails without `[[maybe_unused]]` on the wrapper of `twice_sum`, which only forwarding calls reach, or without the rewritten `format` on the variants (`-Wformat-nonliteral`).

### Diagnostics test: `tests/diagnostics/named_varargs/`

`main.cove`:

```
// Named variadic parameters (spec 7.6): what '...' may forward to, must-use on forwarding calls, and [[inline]].
import c "stdio.h";

int plain(int count, ...) { return count; }
int sum(int count, ...args) { return count; }
[[discardable]] int quiet(int count, ...args) { return count; }

int relay(int count, ...args) {
    sum(count, ...args);
    quiet(count, ...args);
    (void)plain(count, ...args);
    (void)printf("%d\n", ...args);
    int (*pointer)(int, ...) = sum;
    (void)pointer(count, ...args);
    [[inline]] (void)sum(count, ...args);

    return 0;
}

int main() { return relay(0); }
```

`expected.txt`:

```
main.cove:9:5: warning: result of 'sum()' is unused; cast it to (void) to discard it (spec 6)
main.cove:11:11: error: '...' forwards a va_list only to a Cove function defined with a named variadic parameter, such as 'int log(const char *fmt, ...args)' (spec 7.6)
main.cove:12:11: error: '...' forwards a va_list only to a Cove function defined with a named variadic parameter, such as 'int log(const char *fmt, ...args)' (spec 7.6)
main.cove:14:11: error: '...' forwards a va_list only to a Cove function defined with a named variadic parameter, such as 'int log(const char *fmt, ...args)' (spec 7.6)
main.cove:15:22: error: cannot inline 'sum()': it takes a variable number of arguments (spec 7.5)
```

Line 10 gives nothing, since `quiet` is `[[discardable]]`. The `[[inline]]` error comes last because `check_inline_calls` runs after every body is checked.

### Error tests

| Test | `main.cove` | `expect` |
|---|---|---|
| `errors/named_varargs_unnamed_param` | `int sum(int, ...args) { return 0; }` and `int main() { return sum(0); }` | `names every parameter before it` |
| `errors/forward_not_last` | `int sum(int count, ...args) { return count; }`, `int relay(int count, ...args) { return sum(...args, count); }`, `int main() { return relay(0); }` | `expected ')' to close the argument list` |

Each `main.cove` starts with a one-line comment naming the rule and `spec 7.6`, as the other error tests do.

### Unchanged

- A function with plain `...` emits exactly as today: no wrapper, no variant, no `<stdarg.h>` include.
- `run/std_io`, `diagnostics/std_io_must_use` and `diagnostics/inlining` pass unchanged: `stdout.printf(…)` calls `std__io__FILE__printf`, now a wrapper, and `[[inline]] stdout.printf(…)` keeps its error.

---

## Verification

- `make` with clang-tidy clean, `make test`, `make PROFILE=release`.
- The tests of `## Expected Behaviour`, including the stricter manual run of step 11 with gcc and with clang.
- Manual: `build/debug_checked/cove emit tests/run/named_varargs/main.cove -d "$tmp"`; in `"$tmp/lib.c"` the wrapper of `say` is one line preceded by `#line 7`, and `lib__sum__inline__` appears nowhere (`grep -rc sum__inline__ "$tmp"` prints 0 for every file).
- `grep -rn 'std::libc::varargs' lib/std/io.cove` prints nothing.
- Budget: `git diff --numstat main -- src` within the numbers of `## Overview`.

---

## Documentation Impact

**`docs/spec.md`, new section 7.6, after 7.5:**

````markdown
### 7.6 Named variadic parameters

A function may name its variable arguments, `...args` in place of the final `...`. In the body, `args` is a `va_list` that Cove has started with `va_start` and ends with `va_end` when the function returns. The body passes it on or reads it with `va_arg`, and a call whose last argument is `...args` forwards it to another such function:

```
import c "stdio.h";
import c "stdarg.h";

[[gnu::format(printf, 2, 3)]] int say(const char *tag, const char *fmt, ...args) {
    printf("[%s] ", tag);
    return vprintf(fmt, args);
}

int sum(int count, ...args) {
    int total = 0;
    for (int i = 0; i < count; i++) {
        total += va_arg(args, int);
    }
    return total;
}

[[gnu::format(printf, 1, 2)]] int warn(const char *fmt, ...args) {
    return say("warning", fmt, ...args);      // forwards args
}
```

- `...name` may end the parameter list of any function declarator. Only a function definition gives it meaning; in a declaration, a trait's included, the name has no effect, as a parameter name in a prototype has none. Plain `...` keeps its C meaning.
- Every parameter before `...name` must have a name.
- `args` is a parameter of type `va_list`, as in the definition of `vprintf`, so the body does not call `va_start` or `va_end` on it. Where `va_list` is an array type, as on x86-64, `&args` is therefore not a `va_list *`; copy `args` with `va_copy` first. `va_arg` and `va_copy` come from `stdarg.h`, which the module imports like any header (2.4).
- **Forwarding:** a call whose last argument is `...e`, where `e` is a `va_list`, passes `e` in place of variable arguments. `e` may be the function's own `args`, a copy made with `va_copy`, or a `va_list` a function with plain `...` started itself. The callee must be a Cove function whose definition has a named variadic parameter, called in any form of 3.4. A function with plain `...`, a C function, a macro or a function pointer is an error.
- Forwarding passes `e` as C passes a `va_list` to `vprintf`, without a copy, so once the callee has read from it, `e` may only be ended (C23 7.16). To forward the same arguments twice, forward a copy first:

  ```
  va_list copy;
  va_copy(copy, args);
  int once = sum(count, ...copy);
  va_end(copy);
  int twice = once + sum(count, ...args);
  ```

- A forwarding call is a call of the function: its result is must-use unless the function is `[[discardable]]` (6.1), and a function with a return type list forwards in the positions of 6.4, such as `return pair(n, ...args);`.
- A call without `...e`, and `&f`, reach `f` itself, an ordinary variadic C function, so function pointers and C callers work unchanged.
- `inline` on such a function makes no copy (7.5), since C compilers do not inline a function that calls `va_start`. `[[inline]]` reports a call of one, forwarding or not, as one that takes a variable number of arguments (section 8).

The function becomes a wrapper of a second function, its **va_list variant**, named after its symbol (3.6) with `__va__` appended (7.4), which takes its parameters and then `va_list args`, and holds its body. In module `log`, `say` lowers to

```
int log__say(const char *tag, const char *fmt, ...) { va_list args; va_start(args, fmt); int cove_r__ = log__say__va__(tag, fmt, args); va_end(args); return cove_r__; }
int log__say__va__(const char *tag, const char *fmt, va_list args) {
    printf("[%s] ", tag);
    return vprintf(fmt, args);
}
```

and `say("warning", fmt, ...args)` to `log__say__va__("warning", fmt, args)`. The wrapper's temporary has the function's return type as written; a `void` function's wrapper calls the variant as a statement. With no parameter before `...args`, the wrapper calls `va_start(args, 0)`, since C23 reads only its first argument (C23 7.16.1.4). The variant's prototype follows the function's, in the module's header, or in its `.c` file for a `static` function, after `#include <stdarg.h>`. The variant gets the function's attributes, except `deprecated` and `gnu::sentinel`, which stay on the function, and `gnu::format(printf, 2, 3)`, which becomes `gnu::format(printf, 2, 0)`, the form for a function that takes a `va_list`. C code may call the variant with a `va_list` of its own.

Why the lowering is C23-equivalent: the wrapper invokes `va_start` and `va_end` in the same function, as C23 7.16.1 requires, and a `va_list` may be passed to another function, which reads the variable arguments with `va_arg` in order (C23 7.16). The variant's result initializes a temporary of the same type, so no conversion happens, and the wrapper returns it. A forwarding call passes its other arguments to the variant's parameters, which are the function's, so they convert as in a call of the function (C23 6.5.2.2).
````

**`docs/spec.md`, section 8:** add after the last `- [ ]` item:

```markdown
- [ ] **Inlining forwarding calls:** a forwarding call (7.6) calls a function that takes a `va_list`, which C compilers can inline. `inline` and `[[inline]]` could give such calls a copy of the va_list variant (7.5).
```

**`CLAUDE.md`:**
- Architecture item 2, after the sentence about `TypeKind::Results`: "A parameter list ending in `...name` has a named variadic parameter, `Type::va_param`, of type `va_list` as written and never resolved (`Decl::has_va_param`), and a call's last argument `...e` forwards a `va_list` (`Expr::forwards_va`, spec 7.6)."
- Architecture item 4, at the end: "`Checker::check_forwarding` accepts `...e` only for a callee defined with a named variadic parameter and records it in `Expr::va_callee`; `Decl::returns_void` tells the backend whether a definition returns `void` (spec 7.6)."
- Architecture item 5, after the sentence about `return a, b;`: "A function with a named variadic parameter becomes a one-line wrapper (`emit_va_wrapper`) that starts a `va_list`, calls its va_list variant `<C name>__va__`, which holds the body, and ends it; the variant's prototype (`va_variant_head`) follows the function's, after `#include <stdarg.h>`, with `deprecated` and `sentinel` dropped and `format`'s last argument 0, and a forwarding call calls the variant (spec 7.6)."
- Known gaps, at the end of the paragraph: "In a function with a named variadic parameter, the body is the variant's, so `__func__` there names the variant; `args` has unknown type to the frontend; the variant's attributes are matched by name, so `[[gnu::__format__(…)]]` reaches the variant unchanged and the C compiler reports it; whether `...e` is a `va_list`, and a forwarding call's argument count, are left to the C compiler; a return type that is a typedef of `void` the frontend cannot see gives the wrapper a `void` temporary, which the C compiler reports."
- The `std::io` bullet of `## Decisions already made`: replace "Named variadic parameters were deferred, so `printf` forwards with `va_list` and `vfprintf`; `std::io` imports `std::libc::varargs` without re-exporting it, and has no `import c` line." with "`printf` names its variable arguments, `...args`, and passes them to `vfprintf` (spec 7.6); `std::io` imports only `std::libc::io` and has no `import c` line."
- `## Decisions already made`, new bullet after the inlining bullet: "Named variadic parameters (spec 7.6, user decisions, 2026-11-19): `int log(const char *fmt, ...args)`; `args` is a `va_list` Cove starts and ends, and every function defined with one gets a va_list variant `<C name>__va__` that holds its body; `g(x, ...e)` forwards any `va_list` `e` to `g`'s variant, as C passes one to `vprintf`, without a copy; plain `...` keeps C's meaning and has no variant; `inline` makes no copy of such a function and `[[inline]]` rejects its calls."

**`docs/tour.md`:** after the "Cove-shaped I/O" bullet, add:

````markdown
- **Variadic functions:** name the variable arguments, and Cove calls `va_start` and `va_end` for you. Inside, `args` is a `va_list`, which `vprintf` takes and `va_arg` reads, and `...args` as the last argument passes it on to another Cove function that names its own:

```
import std::io;

/** printf with a prefix: args holds the arguments after fmt. */
[[gnu::format(printf, 2, 3)]] int tagged(const char *tag, const char *fmt, ...args) {
    stdout.printf("[%s] ", tag);

    return stdout.printf(fmt, ...args);    // forwards args to std::io's printf
}
```

  Forwarding does not copy `args`, so to pass it on twice, forward a `va_copy` the first time. A function with plain `...` stays C.
````

In the "Inlining across modules" bullet, "such as one of the variadic `stdout.printf`" stays.

**`lib/std/README.md`:**
- Replace the bullet "`std::io` imports `std::libc::varargs` for its own `printf` and does not pass it on. A module that uses `va_list` imports `std::libc::varargs` or `std::libc` itself." with "A module that uses `va_list` imports `std::libc::varargs` or `std::libc`; `std::io` passes on only `stdio.h`."
- Replace the bullet "A method that forwards a format, like `printf`, writes its arguments out by hand with `va_list` and `vfprintf`. In `gnu::format` its indexes count the hidden `self` as parameter 1: `[[gnu::format(printf, 2, 3)]] int printf(const char *format, ...)`." with "`printf` names its variable arguments and passes them to `vfprintf` (spec 7.6), so a function that names its own forwards them with `stdout.printf(format, ...args)`. In `gnu::format` its indexes count the hidden `self` as parameter 1: `[[gnu::format(printf, 2, 3)]] int printf(const char *format, ...args)`."

**`NOTES.md`:** delete item 6 of "What is left" ("Named variadic parameters…") and renumber items 7 and 8 to 6 and 7.

The spec's overview ("six additions") stays as it is, as it did for inlining.

---

## Potential Challenges

- **Copies of AST nodes in `va_variant_head`.** `DeclGroup`, `Type` and `Decl` are plain structs, so the copies are shallow and cheap; they must stay locals of `va_variant_head`, which returns a string.
- **A parenthesized or qualified callee.** `call_text` prints `va_variant_name(*expr->va_callee)`, never `expr_text(expr->lhs)` plus a suffix, so `(say)(fmt, ...args)`, `lib::say(…)` and `T::f(…)` all print the variant's name.
- **Impl functions.** `Type::params` already holds the generated `self` (spec 3.1), so the wrapper passes `self` with the others, and `va_start` names the last parameter, which may be `self`.
- **`static` in impls.** Use `Symbol::is_static` for the variant's specifiers, as `emit_declarations` does.
- **Diagnostic order.** `check_forwarding` runs inside `check_expr`, so its errors come in source order with the must-use warnings; `[[inline]]` errors come after every body.

---

## Critical Files

- [plans/implemented/inlining.md](plans/implemented/inlining.md) — the precedent: copies of a function under a generated name.
- [src/backend/c_printer.cpp](src/backend/c_printer.cpp) — `function_head`, `inline_copy_name`, `inline_copy_head`, `call_text`, `params_text`, `declarator_text`.
- [src/backend/emit_c.cpp](src/backend/emit_c.cpp) — `emit_declarations`, `emit_definition`, `emit_header_copies`.
- [src/sema/check_inline.cpp](src/sema/check_inline.cpp) — `note_call`, `inline_refusal`.
- [src/sema/check.cpp](src/sema/check.cpp) — `check_definitions`, `called_function`, `warn_unused_result`.
- [src/parse/parse_decl.cpp:1028](src/parse/parse_decl.cpp#L1028) — `parse_parameter_list`.
- [lib/std/io.cove](lib/std/io.cove) — the `printf` method this feature rewrites.
- `docs/spec.md` sections 6.1–6.4, 7.4 and 7.5.

---

## Non-Goals

- **Inlining forwarding calls**, through a copy of the va_list variant: recorded as an open question in spec section 8.
- **An automatic `va_copy`** on forwarding: a copy costs on every call that does not need one; the user writes it where needed.
- **A variant for plain `...`:** its body starts the `va_list` itself, so it cannot become a function that takes one.
- **Naming the variant in Cove**, as a function pointer or a type: Cove reaches it only by forwarding.
- **Checking `...e`'s type and the argument count** in the frontend: left to the C compiler, as for every call.
- **Changing the spec's overview list of additions.**

---

## Notes

[^wrapper]: The other shape keeps the body in the variadic function itself and calls `va_end` before every `return` and at the end of the body. Every `return e;` would have to become a temporary, `va_end` and `return`, including `return a, b;` and `return g();` (spec 7.4), and forwarding would still need a function taking a `va_list` with the same body. The split writes the body once and leaves every `return` as it is.

[^one-line]: The wrapper's lines would otherwise map to the body's first source lines under `#line`, which is where a debugger would show them. On one line, `out.sync(function.group->loc)` maps all of it to the function's own line, as the first line of `emit_function_definition` does.

[^declared-type]: Spec 7.4 allows C23 `auto` only for a value that needs no conversion, which this is, but printing the declared return type costs the same one line and keeps a named variadic function, and so `std::io`'s `printf`, compiling on C compilers without C23 `auto`, which the prelude of `emit_c.cpp` still supports.

[^returns-void]: The written return type does not say whether it is `void` when it is a typedef, so the checker, which has the function's semantic type, records `is_void` of its result. The backend has no access to semantic types of declarations, so a `Decl` field is the existing way to hand it over, as `Decl::forced_copy` does for inlining.

[^va-start-zero]: C23 allows `int f(...)` and reads only `va_start`'s first argument. Both gcc 13 and clang 18 compile `va_start(args, 0)` under `-std=c2x -pedantic-errors -Werror`, while clang rejects the one-argument form `va_start(args)` there (`-Wgnu-zero-variadic-macro-arguments`). Naming the last parameter where there is one keeps gcc 11 and 12, which still check it, quiet.

[^unknown-type]: Typing `args` as C's `va_list` would need the module to see `stdarg.h` and would gain nothing: Cove checks no argument types, and a `va_list` has no members for `.` to reach. Leaving the type unresolved also keeps a Cove declaration named `va_list` from capturing the generated parameter.

[^any-va-list]: Accepting any expression costs nothing in the parser or the checker, and it is what makes forwarding a second time possible, through a `va_copy`. A function with plain `...` that starts its own `va_list` can forward it too.

[^no-copy]: C makes the same rule for `vprintf`. A `va_copy` on every forwarding call would cost a copy and a `va_end` where none is needed, against "pay only for what you need", and would need a statement around an expression, which a call in an operand does not have.

[^plain-no-variant]: The user asked for a variant "for every variadic Cove function". A body written for plain `...` calls `va_start` on its own parameters, which a function taking a `va_list` cannot do, so the variant exists only where Cove owns the `va_list`: for a named variadic parameter.

[^attributes]: Checked with gcc 13 and clang 18 under `-std=c2x -pedantic-errors -Werror`: `format(printf, 2, 3)` on a function without `...` is an error in both ("does not refer to a variable argument list"), `format(printf, 2, 0)` compiles and keeps `-Wformat-nonliteral` quiet in a function that passes its format on, `sentinel` without `...` is an error in both, and gcc warns about a call of a `deprecated` function even inside another `deprecated` function. Other attributes either describe the parameters, which are the same, or the function as a whole (`noreturn`, `cold`, `visibility`), which the variant shares; dropping `noreturn` would make gcc warn that a `noreturn` wrapper returns.

[^stdarg-include]: The other places were `cove_types.h` for every program, or the builtins `__builtin_va_list` and `__builtin_va_start`, which tie the generated C to gcc and clang. Writing the include only where a variant is declared costs two lines and touches no other program's C.

[^inline-none]: gcc refuses to inline a function that uses `va_start` ("can never be inlined because it uses variable argument lists"), and clang does not inline one either. The variant could be inlined into forwarding calls, but that needs a third kind of copy and redirected forwarding calls, about ten more lines; it is left to an open question.

---

## Implementation Notes

- **No deviations from the plan.** Every step was implemented as written. The doc comments of `Type::va_param`, `Decl::returns_void` and `Decl::has_va_param` are wrapped over several lines, and the trailing comment on `unused` in `emit_declarations` sits on its own line above it, because the plan's one-line forms ran past the source's 120 columns.
- **Audit round 1, blank lines around multi-line statements.** The fix restores the whitespace rule of `~/.claude/CODE_CONVENTIONS.md`: a statement that spans several lines has a blank line before and after it. The rule applies to the wrapped `callee` ternary in `call_text` and the wrapped `body` initializer in `emit_va_wrapper`, which came from the plan's snippets and were wrapped to fit 120 columns. Nothing reads the rule but reviewers, and the fix adds only blank lines (3 lines), so behaviour and the code budget are unchanged.
- **The audit's advisories, fixed at the user's request (2026-11-19).**
  - **`[[maybe_unused]]` on the variant's `va_list`.** The plan gave the variant a plain `va_list args`, so a body that never reads `args` drew `-Wunused-parameter` under `-Wextra`. `va_variant_head` now adds `maybe_unused` to the copy of `Type::va_param` it appends, and spec 7.6 shows it. The rule is that the variant's head is the function's with the variadic part replaced. Only `va_variant_head` builds that head: both the variant's prototype and its definition come from it, while the wrapper and forwarding calls print only the name. So the attribute reaches every declaration of the variant, and nothing else changes.
  - **A guarded `returns_void`.** `check_definitions` now reads the result type only of a `SemKind::Function`, as `warn_unused_result` and `function_results` do. A definition's type is always one, so behaviour is unchanged, and only `emit_va_wrapper` reads the flag.
  - **One anonymous namespace.** `va_variant_attributes` moved into the first anonymous namespace of `c_printer.cpp`, which removes the extra one.
  - **Spec 7.6** now says that a forwarding call gets no deprecation or sentinel check, because the variant does not carry those attributes.
  - **Tests.** The run test now forwards in more forms: as `m::f`, `T::f` (a static impl function) and `T::Tr::f` (a static trait function), to a parenthesized callee and to a promoted method, and in a destructuring declaration. It also calls a `void` impl method, whose wrapper returns nothing, and a function that never reads `args`. The `m::f` forwarding function is named `forward_sum`: the follow-up audit of these fixes found that the name `sum_of` was hidden by `main`'s local function pointer `sum_of`, so the forwarding call never ran.

    The diagnostics test rejects forwarding to a function that is only declared. The new `tests/project/test_named_varargs.sh` builds the run test with gcc and clang under `-Wall -Wextra -Wformat=2 -Werror`, which automates plan step 11's manual run. It also greps the emitted C for three things: no `__inline__` copy, `[[maybe_unused]]` on the static wrapper, and one `<stdarg.h>` include in the header and one in the `.c`. This follows `tests/project/test_inlining.sh`.
- **Budget.** `git diff --numstat main -- src` gives +198 / −9 lines, net 189 of the 200 allowed. 109 of the added lines are code (net about 104), within the plan's limit of 110.
