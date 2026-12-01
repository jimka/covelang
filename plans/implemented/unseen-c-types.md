---
depends-on: [module-c-visibility]
---

# Unseen C Types — Implementation Plan

## Overview

After `checked-names-and-calls` and `module-c-visibility`, three kinds of C are still invisible to the frontend, so it gives them the unknown type, or misreads them:

- **Lines `#if` drops.** The frontend reads every line of a `.cove` file, also the branch the C compiler skips. So `#ifdef FAST` … `#else` … `#endif` around two definitions of one function is a "defined twice" error, and code only one build compiles is checked in every build. Plan 1 records libclang's skipped runs (`Module::skipped`) only to leave their names unchecked.
- **Function-like macro calls.** `VEC(int) *p = make();` parses as a product, which plan 1 keeps compiling through a transitional rule (row 6, `BlockScope::c_declared`). `DECLARE_COUNTER(hits);` declares a variable the frontend never sees. `FIRST(nodes).value` has no type, so `.` does not auto-deref ([spec 2.4](../docs/spec.md#24-c-headers-and-the-preprocessor), [src/sema/check_expr.cpp:682](../src/sema/check_expr.cpp#L682)). A file-scope `DECL(three);` is misread as a variable `three` of type `DECL` today. And once the frontend reads only the lines a build compiles, `assert(p == self._last)` with a `_last` member declared only `#ifndef NDEBUG` would be a false error in a release build, where C compiles it because `assert` drops its argument.
- **`_Complex` and `_BitInt(N)`.** A header's complex or bit-precise type is unknown ([src/sema/c_headers.cpp:460](../src/sema/c_headers.cpp#L460)). Cove's own `_BitInt(N)` keeps no width, and neither kind takes part in arithmetic ([src/sema/types.cpp:549](../src/sema/types.cpp#L549)).

This plan makes that information available where each decision is made:

- The configured C compiler decides which lines `#if` keeps, in one `-E` run per check (`decide_conditionals`, `src/backend/c_probe.cpp`). Every stage after it sees only those lines, and the generated C holds them without the conditionals.
- libclang answers, in the module's C file, what a function-like macro call is: a type, a statement that declares names, or an expression of some type (`CReader::ask`, `src/sema/c_headers.cpp`). The parser asks while it parses a type, the resolver reads the declarations, and the checker asks for the type of each call's value. The answers are kept in `cove-c-macros.cache`. Each function-like macro also records which of its parameters its expansion uses in this build (`CName::uses`); an argument it drops is neither resolved nor checked. Where Cove needs the type of a call libclang cannot type, it warns that it cannot tell, and why.
- `SemType` gains `_BitInt`'s width, and the usual arithmetic conversions cover both kinds (`src/sema/types.cpp`).

It deletes plan 1's rows 4 and 6, `BlockScope::c_declared`, plan 1's libclang skipped runs and their cache lines, and plan 2's rule for conditional blocks that hold Cove code. Spec 2.4, 7.1, 7.10, 8.3 and 8.8, the rationale, `from-c.md`, the README, `build.md`, `editors.md`, `ARCHITECTURE.md` items 2 to 7 and 9, `CLAUDE.md`'s stage list, seven decision files and two new ones change with it.

**Size budget (hard).** `src/` may grow by at most **505 code lines** net, about **790** in all with the doc comments and blank lines the conventions add. Code lines are counted as `## Verification`'s formula counts them: a line holding only a closing brace counts, blank lines and comments do not. The estimate is 563 code lines added and 61 removed.[^budget] Tests, documents and the VS Code extension are not counted.

---

## Decisions Made by the User

1. This plan is part of the accuracy series (2026-11-30). It closes what the frontend still cannot see once `checked-names-and-calls` and `module-c-visibility` land, so that auto-deref, must-use, method lookup, type arguments and diagnostics work on accurate types instead of the unknown one:
    - types and declarations from function-like macros (`VEC(int) *p = …;`), replacing plan 1's transitional rule, which this plan deletes;
    - the result types of function-like macro calls;
    - `_Complex` and `_BitInt`;
    - Cove declarations inside `#if` and `#ifdef` regions;
    - anything else in `c-headers.md`'s last known gap that the two plans leave open; and a check of the transitive-visibility `size_t` gap.
2. The approach: "If any information is missing where we're trying to make a decision, don't just try to patch it, take a step back, look at what we need to add so that the required information is available when we need it, and plan an implementation and possible restructuring given the new knowledge about the problem at hand. Simple, holistic code is very important."
3. No questions in this series: each open point is decided by the recommendation that best serves the cornerstones and recorded as this plan's choice. Spec section 9 is untouched.
4. Checking macro arguments, function-like macro argument counts and header macros that collide with Cove names belong to the later plan `checked-macro-calls`.
5. From plan 1's rulings: the C compiler is the authority, and valid code gets no false "not declared" error.

Item 1 replaces the part of the user decision of 2026-11-17 (`auto-deref.md`) that function-like macros are C, with `.` on their result plain C member access. Every other choice below is this plan's and may be changed.

---

## Architecture Decisions

### The C compiler decides which lines `#if` keeps

A module whose preprocessor lines include a conditional (`#if`, `#ifdef`, `#ifndef`, `#elif`, `#elifdef`, `#elifndef`, `#else`, `#endif`) is preprocessed once by the configured C compiler, with the build's flags. The probe file is the module's C prefix (plan 1's `c_file_prefix`) with a marker line after each of the module's own preprocessor lines. A marker in the compiler's output means the lines after that preprocessor line are kept.[^compiler-decides]

```c
// cove-kept-0.c: cove_types.h's prelude and the module's headers, then its own lines, each followed by a marker
#line 3 "main.cove"
#ifdef FAST
__cove_kept_4_0__
#line 5 "main.cove"
#else
__cove_kept_4_1__
#line 7 "main.cove"
#endif
__cove_kept_4_2__
```

Run as `<cc words> <cflags> -E -P -w cove-kept-0.c cove-kept-1.c …`, without `FAST` the output holds `__cove_kept_4_1__` and `__cove_kept_4_2__`: lines 6 and 8 on are kept, line 4 is not. The precedent is plan 1's `probe_c_names` (`src/backend/c_probe.cpp`, added by checked-names-and-calls): one run of the configured compiler over probe files, answers cached by the digest of each file without its `#line` lines.

### Only the kept lines reach the parser

`drop_skipped_lines` (`src/parse/parser.cpp`) removes from `Module::tokens`, before parsing:

| Token | Kept when |
|---|---|
| a conditional preprocessor line | never, once the compiler decided the module's conditionals |
| any other preprocessor line, the `j`th | `j` is 0, or the lines after line `j - 1` are kept |
| any other token | the lines after the preprocessor line before it are kept, or no preprocessor line comes before it |

The dropped tokens move to `Module::skipped_tokens`, and `Module::skipped` (added by checked-names-and-calls) records each dropped run of lines. Nothing after this step meets a conditional or a skipped line. So the generated C holds the kept lines without the conditionals, and plan 2 moves every kept file-scope `#define`, `#undef` and `#include` to the top of the module's `.c`.[^drop-conditionals]

| Source, `FAST` undefined | What the parser and the generated C see |
|---|---|
| `#ifdef FAST` `int pick() { return 1; }` `#else` `int pick() { return 2; }` `#endif` | `int pick() { return 2; }` |
| `#ifndef NDEBUG` `char *_last;` `#endif` in a struct body, with `-DNDEBUG` | a struct without `_last` |
| `#ifdef BIG` `#define LEN 64` `#else` `#define LEN 16` `#endif` | `#define LEN 16`, at the top of the `.c` |
| `#ifndef GREETING` `#define GREETING "hello"` `#endif`, with `-DGREETING='"hi"'` | nothing |

A compiler that cannot be started, or fails, stops the build: `error: Cove needs the C compiler to tell which lines '#if' keeps, and 'cove-no-such-compiler' could not be started (spec 2.4)`. An error the compiler reports at a line of the module's file, such as an active `#error`, is reported there.[^cannot-tell]

### libclang says what a function-like macro call is

A **macro call** is a call of a function-like macro of the module's C file: the callee is an unqualified name that no local and no Cove declaration names, and `find_in_c_file` (added by module-c-visibility) gives a macro with `CName::function_like` (added by checked-names-and-calls). `CReader::ask(module, snippet, tags)` parses the module's C file with a C `snippet` after it, and reads three probe declarations back, whichever the snippet holds:

| Probe | Answer field | Read as |
|---|---|---|
| `typedef <call> __cove_type__;` | `MacroAnswer::type` | the type the call names; null when the typedef is invalid |
| `void __cove_stmt__(void) { <call>; }` | `MacroAnswer::declares` | each variable or function the body declares at its own level, with its type, unknown when invalid |
| `void __cove_value__(void) { __typeof__((<call>)) *__cove_result__; }` | `MacroAnswer::value` | the pointee of `__cove_result__`'s type: the call's type, `void` included; null when invalid |

The precedent is `HeaderReader::type_macros` ([src/sema/c_headers.cpp:362](../src/sema/c_headers.cpp#L362)): a parse of the context with probe declarations after it, read back by name. It also follows plan 1's typedef probe for object-like macros.[^macro-questions]

The **raw question** of a call is the first two probes, with the call written as its tokens are, `name` then `(`, the tokens up to the matching `)` joined by single spaces, then `)`. The **value question** is the third probe, built by the checker from the checked arguments (below). One parse of the C file is kept for the questions of one context, with a precompiled preamble, so a second question costs only its snippet.[^preamble]

A function-like macro whose replacement list is empty or one parenthesized group, `#define MAX(a, b) ((a) > (b) ? (a) : (b))` and glibc's `assert`, is never a type or a declaration, since no C declaration starts with `(`. Its calls get no raw question (`CName::parenthesized`).[^parenthesized]

### A macro call that names a type is a type specifier

Where the parser may start a type (a declaration, a cast, `sizeof`, a type argument), `Parser::at_macro_type` is true at a macro call whose raw answer has a type. `parse_explicit_type_specifier` then makes a `Type` of the new kind `TypeKind::Macro`: the macro's name in `Type::name`, the call's text in `Type::macro_text`, and the answer's type in `Type::macro_type`. The backend prints the text as written; the checker lowers it to `macro_type`; the resolver resolves the name as a C name, so plan 1's and plan 2's rules for C names apply to it and the index records it. The precedent is `TypeKind::Typeof` and `parse_typeof_specifier` ([src/parse/parse_decl.cpp:1078](../src/parse/parse_decl.cpp#L1078)): a type specifier that carries an operand.[^raw-text]

| Code, with `#define VEC(T) struct vec_##T` | Read as |
|---|---|
| `VEC(int) *p = make();` | a declaration of `p`, a `struct vec_int *` |
| `VEC(int) v;`, `static VEC(int) *g;`, `struct H { VEC(int) *items; }`, `void f(VEC(int) *v)` | declarations |
| `(VEC(int) *)q`, `sizeof(VEC(int))`, `va_arg(ap, VEC(int))`, `Box<VEC(int)>` | a type |
| `MAX(a, b) * c;` | an expression: `MAX` is parenthesized |
| `twice(2) * p;` (`twice` a Cove function) | an expression, as plan 1's table says |

Where only a type may come (a file-scope, member or parameter declaration), a macro call whose answer names no type is an error: `'DECL(three)' does not name a type, and Cove does not read the declarations a macro call expands to outside a function body; put the call in a header and import it with 'import c' (spec 2.4)`.[^non-type-error]

### A macro call statement declares what its expansion declares

An expression statement that is exactly a macro call gets its raw answer in `Stmt::macro_answer`. The resolver declares each name of `declares` in the current block as a **C local**: a `CName` of the module (`Module::c_locals`) with the answer's type and the statement's place, bound like a local through `LocalRef::c_name` and named by `NamePath::c_decl`. The checker types it from the `CName`, and the backend prints it as written. The precedent is `LocalRef` and `find_local` ([src/sema/resolve.cpp:916](../src/sema/resolve.cpp#L916)) for scope, and `NamePath::c_decl` for C names.[^declares]

| Code | After it |
|---|---|
| `#define DECLARE_COUNTER(name) int name = 0`, `DECLARE_COUNTER(hits); hits += 2;` | `hits` is an `int`, declared at the statement |
| `#define FNPTR(name) int (*name)(int)`, `FNPTR(cb);` | `cb` is an `int (*)(int)` |
| `FD_ZERO(&set);` (`do { … } while (0)`) | nothing declared: its declarations are in an inner block |
| `assert(x > 0);` | not asked: `assert` is parenthesized |

This replaces plan 1's row 6 and `BlockScope::c_declared`, which are deleted.

### A macro call's value has the type C gives it, with each argument as its Cove type

`Checker::macro_call_type` (`src/sema/check_macros.cpp`) asks a value question after the call's arguments are checked. Each argument is written as:

| Argument | Written as | Example |
|---|---|---|
| a type argument | its C spelling (`c_type_spelling`) | `struct std__string__String` |
| a literal | its spelling | `1`, `'a'`, `"x"`, `true`, `nullptr` |
| a name with no binding and no type (plan 1's row 5) | its spelling | `_tag` in `offsetof(String, _tag)` |
| any other argument whose type is known and holds no type parameter | a **stand-in** `(*(__typeof__(<type>) *)0)`, an lvalue of the argument's type | `(*(__typeof__(struct main__Node *[1]) *)0)` for `Node *nodes[1]` |
| anything else | not asked: the call keeps the unknown type | `x` of type `T` in a generic body |

Before the probe, the snippet defines each Cove struct, union or instance the arguments hold by value, from its `TagInfo` fields, and forward-declares those they reach through pointers. A Cove enum is `enum X : <its base, or int>;`. These are the question's **Cove tags**, which the answer maps back to their `TagInfo`s.[^stand-ins]

| Call | Type |
|---|---|
| `FIRST(nodes)`, `#define FIRST(list) ((list)[0])`, `Node *nodes[1]` | `Node *`, so `FIRST(nodes).value` is `FIRST(nodes)->value` |
| `MAX(1, 2.5)` | `double` |
| `isdigit(c)` (glibc's macro) | `int` |
| `offsetof(String, _tag)` | `unsigned long` |
| `MAKE_DIV()`, `#define MAKE_DIV() div(17, 5)` | `div_t` |
| `C_CALL(1)`, `#define C_CALL(x) (x)` | `int` |
| `CAT(a, b)`, `#define CAT(a, b) a##b`, with a local `ab` | unknown: the probe has no `ab`, and the call is left to C as today |
| `assert(i < n);` as a statement | not asked: the value of an expression statement's own call is thrown away |

### An argument the expansion drops is neither resolved nor checked

`CName::uses` holds, for a function-like macro, one flag per parameter, the variadic part last: whether the macro's expansion in this C file holds that argument as a token outside string and character literals. `HeaderReader::type_macros` computes it in the probe parse it already makes, so no question is asked. Each function-like macro a file defines gets a probe that expands a call with a distinct marker per parameter and turns the result into a string:

```c
#define __COVE_STRING(...) #__VA_ARGS__
#define __COVE_EXPANDED(...) __COVE_STRING(__VA_ARGS__)
static const char __cove_uses_assert[] = __COVE_EXPANDED(assert(__cove_arg_0__));
```

The string is read back from the initializer's `StringLiteral` cursor. A parameter is used when its marker is a whole identifier of the text outside literals. Stringizing and pasting do not count: a stringized argument is not compiled, and a pasted one becomes part of another name. The precedent is `type_macros`' value probe of each object-like macro.[^uses]

In the resolver, an argument of a macro call whose flag is false is **dropped** (`Expr::dropped`): it is not resolved, so it records no finding, and the checker gives it no type. The value question and the backend both write it as the tokens the parser recorded for it (`Expr::macro_arg_text`), so a pasted or stringized argument expands as C expands it. The C compiler, which reads the same definitions with the same flags, never compiles it.

| Code | Build | Result |
|---|---|---|
| `assert((char *)p == self._last);`, `_last` declared under `#ifndef NDEBUG` | `--release` (`NDEBUG`) | no diagnostic: `assert(expr)` is `(__ASSERT_VOID_CAST (0))`, which drops `expr` |
| the same | debug | checked: `_last` exists |
| `assert(self._lsat > 0);` | debug | `'struct Arena' has no member named '_lsat'` |
| `#define NAME(x) #x`, `NAME(any tokens at all)` | any | no diagnostic: `x` is only stringized |
| `#define FIRST_OF(a, b) (a)`, `FIRST_OF(1, nope)` | any | no diagnostic for `nope` |
| `#define MAX(a, b) ((a) > (b) ? (a) : (b))`, `MAX(x, nope)` | any | `nope` is checked as plan 1 says: both arguments are used |

A flag list that could not be read (the probe's expansion failed) is empty, and every argument is used, as today. What else a used argument is (an expression, a member name, a type) stays plan 1's row 5 until `checked-macro-calls`.

### A macro call Cove cannot type says so where its type is needed

A value question libclang cannot answer keeps its first error in the snippet as `MacroAnswer::problem`; a call the checker cannot ask keeps the reason it could not. The checker notes both per call (`Checker::_untyped_calls`). Where a decision needs the type of such a call's value, parentheses aside, it warns, and the code is printed as written, as today:

- `.` or `?.` on it, a method call on it, `??` after it: `Cove cannot tell the type of this call of 'CAT', so '.x' is printed as written: with stand-ins for its arguments, C reports "use of undeclared identifier 'ab'" (spec 2.4)`;
- in a generic body: `…: an argument's type depends on 'T' (spec 2.4)`;
- an argument whose type is unknown: `…: the type of its argument 'p' is unknown (spec 2.4)`.

A call whose value nothing uses this way says nothing, since no decision depends on its type. A type argument of unknown type is already an error (spec 8.3).[^cannot-tell-type]

### Answers are kept in `cove-c-macros.cache`

A question is identified by the digest of its context's key and its snippet. `CReader` keeps every answer of a run in memory, and `cove-c-macros.cache`, beside `cove-c-headers.cache`, keeps them across runs while the header cache's digest (`Program::c_headers_digest`, added by checked-names-and-calls) is the same. `generate_c` saves the file once, at its end, when the run asked a question the file did not answer. The answer's types are written as the header cache writes types, numbered within the answer. A tag is written as its index in the header cache, or as `c<k>` for the question's `k`th Cove tag. An answer whose type holds a C tag the header cache does not hold (a struct a macro call defines) is kept for the run only.[^answers-cache]

The header cache gains a `usr` line per tag. A parse made for a question then finds a header's tag by its USR also when the header cache was read, so `div_t` from a question is the `div_t` of the headers.

### `_BitInt(N)` and `_Complex` are semantic types with C's arithmetic

`SemType::bits` holds `N` for `_BitInt(N)` and `unsigned _BitInt(N)`; `TypeTable::bit_int` makes them. The three complex kinds already exist (`BuiltinKind::FloatComplex` …). Both kinds are arithmetic (`is_arithmetic`), and `TypeTable::common_arithmetic` and `promoted` follow C23 6.3.1.1 and 6.3.1.8. The precedent is the 128-bit integers ([spec 7.10](../docs/spec.md#710-128-bit-integers)): built-in types with a conversion rank.[^bitint]

An integer's rank orders by width first. At one width a standard type ranks above a bit-precise one, and `long long` above `long`. Bit-precise types are not promoted.

| Operands | Type |
|---|---|
| `_BitInt(24)`, `int` | `int`: the standard type is wider |
| `_BitInt(8)`, `_BitInt(8)` | `_BitInt(8)`: no promotion |
| `unsigned _BitInt(64)`, `long` | `unsigned long`: `long` ranks higher but is not wider |
| `_BitInt(128)`, `unsigned long` | `_BitInt(128)`: higher rank and wider |
| `double _Complex`, `float` | `double _Complex` |
| `float _Complex`, `double` | `double _Complex` |
| `float _Complex`, `int` | `float _Complex` |

The rest of the model:

- Cove source: the width of `_BitInt(N)` is a decimal literal, as a vector's lane count is (`decimal_count`, spec 7.11). Anything else is an error, and so is a signed width below 2 or an unsigned width below 1.[^bitint-literal]
- C headers: `CXType_Complex` maps by its element type, and a canonical type libclang spells `_BitInt(N)` or `unsigned _BitInt(N)` maps to its width. `_Complex int` and other GNU complex integers stay unknown.
- Type arguments: both kinds are accepted, mangled `bitint24`, `unsigned_bitint24`, `float_complex`, `double_complex`, `long_double_complex`. Spec 8.3's error row loses `_BitInt(N)`, whose reason, that Cove cannot see its type, is gone.[^bitint-type-args]
- Impls: still not on them, as spec 3.8 says; `allowed_type` keeps them out by name, and its message says so.
- Operator traits (spec 8.8): a bit-precise type meets all six; a complex type meets `Eq` and the arithmetic ones, not `Ord`, since C has no `<` on complex numbers.

### The transitive `size_t` gap is closed by the two plans

`c-headers.md`'s second known gap is a parse error and an unknown type for a name a module's own header and a lower module's header both bring through a shared guarded sub-header. Plan 1 makes `size_t *p` parse wherever a program's header declares the typedef. Plan 2 makes the oracle and name resolution look a name up in the module's own C file (`find_in_c_file`), where its row 9 binds it, typed, with a warning naming the module that exposes it. Spec 2.4 says that such a name is not made visible by the module's own header, so the warning is accurate. This plan changes nothing there, and checks the gap's text, which plan 2 rewrites.[^size-t]

---

## Public API

```cpp
// src/sema/types.h
struct SemType {
    // … existing fields, then:
    uint32_t bits = 0;  // Builtin BitInt and UnsignedBitInt: N of `_BitInt(N)`
};

class TypeTable {
    // … existing members, then:
    /** `_BitInt(bits)`, or `unsigned _BitInt(bits)` when `is_unsigned` (C23 6.2.5). */
    const SemType *bit_int(bool is_unsigned, uint32_t bits);
};

bool is_complex(const SemType *type);    // `float _Complex`, `double _Complex`, `long double _Complex`
bool is_bit_int(const SemType *type);    // `_BitInt(N)` and `unsigned _BitInt(N)`

/**
 * A declaration of `name` with semantic type `type` as C spells it, for a question's definitions (CReader::ask); an
 * array has one element, since semantic types keep no size.
 */
std::string c_declaration(const SemType *type, const std::string &name);

/** The C every generated translation unit starts with (cove_types.h); moved here from emit_c.cpp's PRELUDE. */
extern const std::string_view C_PRELUDE;
```

```cpp
// src/sema/c_headers.h
struct CName {
    // … existing fields and those of checked-names-and-calls, then:
    /** A function-like macro whose replacement list is empty or one parenthesized group: never a type or a declaration. */
    bool parenthesized = false;
    /** A function-like macro: per parameter, the variadic part last, whether its expansion uses that argument; empty when not known. */
    std::vector<bool> uses;
};

/** What libclang says of C written after a module's C file (CReader::ask): each null or empty when the snippet has no such probe. */
struct MacroAnswer {
    const SemType *type = nullptr;   // `typedef <call> __cove_type__;`: the type a macro call names
    std::vector<std::pair<std::string, const SemType *>> declares;  // `<call>;` in a block: each name, its type
    const SemType *value = nullptr;  // `__typeof__((<call>)) *__cove_result__;`: the call's type
    std::string problem;             // when `value` is null: libclang's first error in the snippet
};

class HeaderReader;

/**
 * libclang's view of every module's C file, for one check: the headers (spec 2.2, 2.4, 2.5), then the questions the
 * parser, the resolver and the checker ask about macro calls, kept in `cove-c-macros.cache`. Replaces read_c_headers.
 */
class CReader {
public:
    CReader(Program &program, const std::vector<std::string> &cflags, const std::string &c_dir);
    ~CReader();

    /** read_c_headers' work: fill each module's C names, `program.c_macros` and the C tags; false after reporting. */
    bool read();

    /**
     * Parse `module`'s C file with `snippet` after it, once per distinct context and snippet in this run and the cache,
     * and read its probes; `cove_tags` are the Cove tags the snippet defines or declares, in its order.
     */
    const MacroAnswer &ask(const Module &module, const std::string &snippet, const std::vector<TagInfo *> &cove_tags);

    /** The raw question of the macro call written as `text` (Parser::macro_call_text): its type and declarations. */
    const MacroAnswer &macro_call(const Module &module, const std::string &text);

    /** Write `cove-c-macros.cache` when this run asked a question it did not answer; false after reporting. */
    bool save();

private:
    std::unique_ptr<HeaderReader> _reader;
};
```

```cpp
// src/program.h
// struct Module
/** The tokens drop_skipped_lines removed: lines the build skips and the decided conditionals (spec 2.4). */
std::vector<Token> skipped_tokens;
/** The C locals macro call statements declare (spec 2.4), which LocalRef::c_name points into. */
std::deque<CName> c_locals;
// Module::skipped (added by checked-names-and-calls) is now set by drop_skipped_lines; Module::is_skipped is deleted.

// struct Program
/** libclang's view of the C files for the check being run; set by generate_c. */
CReader *c_reader = nullptr;
```

```cpp
// src/parse/ast.h
enum class TypeKind : uint8_t { …, Typeof, /** A call of a function-like macro that names a type (spec 2.4). */ Macro, … };

struct Type {
    // … existing fields, then:
    /** Macro: the call as macro_call_text writes it, printed as written; `name` is the macro's name. */
    std::string macro_text;
    /** Macro: the type libclang gives it. */
    const SemType *macro_type = nullptr;
};

struct LocalRef {
    // … existing fields, then:
    const CName *c_name = nullptr;  // a variable or function a macro call statement declares (spec 2.4)
};

struct Expr {
    // … existing fields, then:
    /** Parsing: an argument of a call of a function-like macro, its tokens joined by single spaces. */
    std::string macro_arg_text;
    /** Resolution: an argument the macro's expansion drops in this build (CName::uses): not resolved or checked. */
    bool dropped = false;
};

struct Stmt {
    // … existing fields, then:
    /** Parsing: for an expression statement that is a macro call, libclang's answer, whose declarations it declares. */
    const MacroAnswer *macro_answer = nullptr;
};
```

```cpp
// src/parse/parser.h
class TypeOracle {
    // … existing members, then:
    /**
     * libclang's raw answer for a call of `name` written as `text`, when `name` is a function-like macro of the module's
     * C file that no Cove declaration names; an empty answer for a parenthesized one; null for any other name.
     */
    virtual const MacroAnswer *macro_call(std::string_view name, const std::string &text) const = 0;

    /** True if `name`, unqualified, is a function-like macro of the module's C file that no Cove declaration names. */
    virtual bool names_function_macro(std::string_view name) const = 0;
};

/** Remove from `module.tokens` what the C compiler skips, as `kept` says per preprocessor line (decide_conditionals). */
void drop_skipped_lines(Module &module, const std::vector<bool> &kept);

// src/sema/collect.h
ModuleTypeOracle(const Module &module, CReader &reader);
```

```cpp
// src/backend/c_probe.h
/**
 * Preprocess each module whose own preprocessor lines hold a conditional with the C compiler of `cmd`, in one `-E` run,
 * through `cove-c-kept.cache`, and drop the lines it skips (drop_skipped_lines); false after reporting why it could not.
 */
bool decide_conditionals(Program &program, const CcCommand &cmd, const std::string &c_dir);

// src/backend/emit_c.h (c_file_prefix added by checked-names-and-calls)
std::string c_file_prefix(const Program &program, const Module &module, const std::string &markers = "");

// src/sema/c_headers.h (directives_source added by checked-names-and-calls)
std::string directives_source(const Module &module, unsigned first_line, std::vector<unsigned> *starts,
                              const std::string &markers = "");
```

```cpp
// src/sema/check_internal.h
const SemType *macro_call_type(Expr *call, const CName &macro);
/** Warn that Cove cannot tell the type of `operand`, a call _untyped_calls holds, so that `use` is printed as written. */
void note_untyped_call(const Expr *operand, const std::string &use);
std::unordered_map<const Expr *, std::string> _untyped_calls;  // each macro call without a type: why
```

Removed: `read_c_headers` (now `CReader::read`), `Module::is_skipped`, plan 1's `Context::skipped`, `BlockScope::c_declared`, and plan 2's `Module::kept_in_place` and `NameProblem::OwnLineInPlace`.

---

## Internal Structure

**The question's parse.** `HeaderReader::question_unit(module)` returns a parse of `context_source(module) + C_PRELUDE + snippet`, where `context_source` is the text `HeaderReader::parse` reads for the module's context (`headers_source` and `directives_source`, factored out of `parse`). It keeps one unit and the key of its context. A question of the same context calls `clang_reparseTranslationUnit` with the new text; another context disposes the unit and parses again. The options are `CXTranslationUnit_PrecompiledPreamble | CXTranslationUnit_SkipFunctionBodies | CXTranslationUnit_LimitSkipFunctionBodiesToPreamble`, so the headers become the preamble and the probes' bodies are read. The prelude comes after the headers, as declarations, so that the preamble holds the headers only.

**Reading the probes.** `HeaderReader::read_answer(unit, cove_tags)` visits the unit's top-level cursors by name:

- `__cove_type__`, a valid `TypedefDecl`: `convert(clang_getTypedefDeclUnderlyingType(cursor))`.
- `__cove_stmt__`: each `VarDecl` and `FunctionDecl` child of a `DeclStmt` child of its body, with `convert(clang_getCursorType(child))`, or the unknown type when `clang_isInvalidDeclaration`.
- `__cove_value__`: the `VarDecl` `__cove_result__` in its body, when valid: `convert(clang_getPointeeType(clang_getCursorType(var)))`.

While it reads, `_question_tags` maps each Cove tag's kind and C name without its keyword (`main__Node`) to its `TagInfo`. `tag_of` returns that `TagInfo` before it looks at `_tags`, so a Cove tag is never recorded as a C tag.

**The raw snippet** (`macro_call`), for `VEC(int)`:

```c
typedef VEC(int) __cove_type__;
void __cove_stmt__(void) {
    VEC(int);
}
```

**The value snippet** (`macro_call_type`), for `offsetof(String, _tag)` in `std::string`:

```c
struct std__mem__Allocator;
struct std__string__String { char *_data; unsigned long _len; struct std__mem__Allocator *_alloc; … };
void __cove_value__(void) {
    __typeof__((offsetof(struct std__string__String, _tag))) *__cove_result__;
}
```

The definitions come inner tags first, each once; a field prints with `c_declaration(field.type, field.name)`.

**The uses scan.** The probe's `StringLiteral` spelling is unescaped (`\\` and `\"`), then scanned once: a `"` or `'` starts a literal that ends at the next unescaped one and is skipped; any other run of letters, digits and `_` is one identifier. Parameter `i` is used when an identifier is exactly `__cove_arg_<i>__`.

| Macro | Expanded text | `uses` |
|---|---|---|
| `assert(expr)` under `NDEBUG` | `((void) (0))` | `0` |
| `assert(expr)` without it | `((void) sizeof ((__cove_arg_0__) ? 1 : 0), __extension__ ({ if (__cove_arg_0__) ; else __assert_fail ("__cove_arg_0__", …); }))` | `1` |
| `#define CAT(a, b) a##b` | `__cove_arg_0____cove_arg_1__` | `00` |
| `#define LOG(fmt, ...) printf(fmt, __VA_ARGS__)` | `printf(__cove_arg_0__, __cove_arg_1__)` | `11` |

**`macro_call_text`** (`Parser`), from the name's token: the name, `(`, every token up to the matching `)` joined by single spaces, `)`. Empty when no `(` follows or the parentheses do not close before the end of the tokens.

| Source | Text |
|---|---|
| `VEC( int )` | `VEC(int)` |
| `MAX(a,b)` | `MAX(a , b)` |
| `MAKE_DIV()` | `MAKE_DIV()` |

**The answers cache.** `cove-c-macros.cache`: the digest of the rest on the first line, `Program::c_headers_digest` on the second, then per answer:

```text
answer <question digest> <type count> <type> <value> <declared count>
type <kind> <quals> <builtin> <variadic> <tag> <base> <count> <params…> <lanes> <bits>
declared <type> <name>
```

Type indexes count from 1 within the answer, 0 being none. `<tag>` is `0`, a header cache tag index, or `c<k>`. `write_type` and `read_type` take the type-index map and a function that writes or reads the tag field, so the header cache and the answers share them. The file is read when `CReader::read` is done and `c_headers_digest` is not empty; an answer is decoded when a question asks for it.

**The conditionals probe.** `decide_conditionals`:

1. For each module with a conditional among its `directive_lines`, build `c_file_prefix(program, module, "__cove_kept_<index>_")`: `directives_source` writes, after each preprocessor line's text, a line `<markers><k>__`.
2. Look each file up in `cove-c-kept.cache` by its digest without `#line` lines. The cache shares plan 1's key (`ProbeCache`, below). A line is `kept <digest> <one 0 or 1 per preprocessor line>`.
3. Write the files without an answer as `cove-kept-<k>.c`, run `<cc words> <cflags> -E -P -w <files…>` with `run_process`, output in `cove-kept.log`, and set `kept[k]` for each marker the output holds.
4. A status other than 0 reports each line of the log of the form `<file>.cove:<line>:<col>: error: <message>` at its place, else the general error of `## Architecture Decisions`, and returns false.
5. Call `drop_skipped_lines(module, kept)` for each module, rewrite the cache, and delete the probe files and the log.

`ProbeCache` is plan 1's cache code made a class: its key (the header cache's digest, the compiler's words, the digest of each word's file on `PATH`, the flags), `load(path)`, `get(digest)`, `put(digest, line)` and `save()`. `probe_c_names` keeps `cove-c-probe.cache` through it, and `decide_conditionals` keeps `cove-c-kept.cache`.

**The order in `generate_c`**: lex every module, `reader.read()`, `decide_conditionals`, then plan 1's and plan 2's order (parse, collect, parse bodies, resolve, report names, check, …), each `ModuleTypeOracle` built with the reader, and `reader.save()` last, whatever the result.

---

## Ordered Implementation Steps

1. **Moves.** Move `PRELUDE` from [src/backend/emit_c.cpp:53](../src/backend/emit_c.cpp#L53) to `src/sema/types.cpp` as `C_PRELUDE`, declared in `types.h`; `emit_c.cpp` writes `C_PRELUDE`. Move `directive_name`, which module-c-visibility moved to `src/sema/resolve.cpp`, to `src/lex/lexer.cpp`, declared in `lexer.h`, and add `bool is_conditional_directive(const Token &)` beside it (the eight names of `## Architecture Decisions`). Check: `make`; `grep -n 'PRELUDE' src/backend/emit_c.cpp` finds only `C_PRELUDE`.

2. **Data.** Add the members of `## Public API` to `src/sema/types.h`, `src/sema/c_headers.h`, `src/program.h` (with `#include <deque>` and a forward declaration of `CReader`), `src/parse/ast.h` (forward declaration of `MacroAnswer`) and `src/parse/parser.h`. `TypeTable::make`'s key ([src/sema/types.cpp:209](../src/sema/types.cpp#L209)) gains `type.bits`. Add `TypeKind::Macro` after `Typeof` and a `case TypeKind::Macro:` to each switch over the kind: [src/sema/resolve.cpp:197](../src/sema/resolve.cpp#L197), [src/sema/check.cpp:128](../src/sema/check.cpp#L128), [src/backend/emit_c.cpp:310](../src/backend/emit_c.cpp#L310), [src/backend/c_printer.cpp:662](../src/backend/c_printer.cpp#L662) and the declarator switch at line 727. Each does nothing yet. Check: `make`.

3. **Bit-precise and complex types** in [src/sema/types.cpp](../src/sema/types.cpp):
    - Add `TypeTable::bit_int`, `is_complex`, `is_bit_int` and `c_declaration`. `spelled` (line 838) prints `_BitInt(N)` with its width, and an array with one element, `inner[1]`, parenthesizing an `inner` that starts with `*`.
    - `is_integer` (line 639) includes bit-precise types; `is_arithmetic` (line 648) includes complex ones.
    - Replace the integer part of `common_arithmetic` (line 549) by the rank rule of `## Architecture Decisions`: `integer_width` and a comparable `integer_order` (width, standard, `IntegerRank`), and an `unsigned_counterpart`. The `same_width` special case goes; the general rule gives its answer. Add the complex rule before the real floating one.
    - `promoted` (line 526) returns a complex or bit-precise type without its qualifiers.
    - `describe_type` (line 599) and `mangled_type` (line 874) spell the two kinds as `## Architecture Decisions` gives them.

    Then elsewhere:
    - `Checker::lower_base` ([src/sema/check_type.cpp:52](../src/sema/check_type.cpp#L52)): a `_BitInt` with `bitint_width` lowers to `bit_int` of `decimal_count(width->text)` when the width is an `IntLiteral`, else reports the errors of `## Expected Behaviour` and lowers to the unknown type.
    - `unusable_type_argument` (line 265) loses its `bit_int` clause.
    - `allowed_type` ([src/sema/collect_impls.cpp:121](../src/sema/collect_impls.cpp#L121)) rejects `is_complex` and `is_bit_int` bases; its message (the caller's) names them.
    - `satisfies_intrinsically` ([src/sema/impls.cpp:196](../src/sema/impls.cpp#L196)): `Ord` is false for a complex type.
    - `HeaderReader::convert_unqualified` ([src/sema/c_headers.cpp:420](../src/sema/c_headers.cpp#L420)): `CXType_Complex` by `clang_getElementType`'s kind, and a `CXType_Unexposed` whose `clang_getTypeSpelling` is `_BitInt(N)` or `unsigned _BitInt(N)`.
    - `write_type` and `read_type` (lines 1009, 971) write and read `bits` after `lanes`.

    Check: `make`; a scratch file with `_BitInt(24) a = 1; (a + 1).x;` reports `.x` on `int`.

4. **Dropping skipped lines.** Add `drop_skipped_lines` to [src/parse/parser.cpp](../src/parse/parser.cpp) beside `lex_module` (added by checked-names-and-calls), by the table of `## Architecture Decisions`: one walk of `module.tokens` with the index of the last preprocessor line seen. It fills `skipped_tokens` and `Module::skipped`, a run `(k, k + 1)` per preprocessor line `k` whose following lines are dropped. Check: `make`.

5. **The conditionals probe.**
    - Give `directives_source` (added by checked-names-and-calls) and `c_file_prefix` the `markers` parameter.
    - Make plan 1's cache code in `src/backend/c_probe.cpp` the `ProbeCache` class of `## Internal Structure`; `probe_c_names` uses it.
    - Add `decide_conditionals` to `c_probe.cpp`, declared in `c_probe.h`.
    - `generate_c` ([src/main.cpp:514](../src/main.cpp#L514)) calls it after the headers are read and returns false when it fails.

    Check: a scratch file with `#ifdef FAST` around one `int pick()` and `#else` around another builds, prints 2, and its `.c` holds no `#ifdef`; with `--cflag -DFAST` it prints 1.

6. **Deleting what the probe replaces.**
    - Plan 1: the `clang_getSkippedRanges` reading in `HeaderReader::parse` and `Context::skipped`; the `skip` cache lines in `write_entries` and `read_entries`; the line in `read_exports` that sets `module.skipped`; `Module::is_skipped`; row 4 in `Resolver::check_bound`; the skipped-line test in `Checker::check_call_arguments`.
    - Plan 2: in `find_hoisted_directives`, the conditional-block handling, `Module::kept_in_place`, the `is_skipped` test of the redefinition check; row 2's "line kept in place" case and `NameProblem::OwnLineInPlace` with its message in `src/sema/names.cpp`. `find_hoisted_directives` now moves every file-scope `#define`, `#undef`, `#include`, `#error` and `#warning`.

    Check: `grep -rn 'is_skipped\|kept_in_place\|OwnLineInPlace\|clang_getSkippedRanges' src/` finds nothing.

7. **`CReader`.** In [src/sema/c_headers.cpp](../src/sema/c_headers.cpp):
    - Add `CReader`, which owns the `HeaderReader`; `read()` is `read_c_headers`' body (line 1117), which goes. Factor `context_source(module)` out of `parse` (line 773).
    - Add `question_unit`, `read_answer`, `_question_tags` and its test in `tag_of` (line 481), `ask` and `macro_call`, as `## Internal Structure` says.
    - Load the answers after the headers, as `## Internal Structure` says; `save()` writes them.
    - In `record` (line 299), set `parenthesized` from `clang_tokenize` over the macro's extent: skip the name and its parameter list, then the rest is empty or opens with `(` whose match is its last token. Dispose the tokens.
    - In `type_macros` (line 362), collect the function-like macros a file defines too (`visit_macro_name`), with their parameter counts from the same tokens as `parenthesized`, and append the `__COVE_EXPANDED` probe of `## Architecture Decisions` per macro after the two `#define` lines. In `record`, set `uses` from the probe's string by the scan of `## Internal Structure`.
    - `read_answer` sets `problem` from the unit's first error located in the snippet (`clang_getPresumedLocation` gives `cove-question`, which a `#line 1 "cove-question"` before the snippet names).
    - Write and read `parenthesized` and `uses` (a string of `0` and `1`, `-` when empty) beside `function_like` on `macro` cache lines, and `problem` on an answer's `problem` line, and a `usr <tag index> <usr>` line per `_tags` entry (write_entries line 1070), which `read_entries` puts back into `_tags`.
    - `generate_c` builds the `CReader`, sets `program.c_reader`, calls `read()` where it called `read_c_headers`, and `save()` before it returns.

    Check: `make`; `cove check` of `tests/run/unknown_types/main.cove` twice writes `cove-c-macros.cache` only on the first run (its time stamp).

8. **The parser.**
    - `ModuleTypeOracle` ([src/sema/collect.h:29](../src/sema/collect.h#L29)) takes the reader; `macro_call` checks `find_unqualified` and `find_in_c_file`, returns a static empty answer for a parenthesized macro, else `reader.macro_call(module, text)`. Both constructions in `generate_c` pass the reader.
    - Add `Parser::macro_call_text(ahead)` and `Parser::at_macro_type(ahead)`: an identifier at `ahead` with `(` after it, no entry in `_scopes`, and an oracle answer with a type.
    - `at_type_name_start` ([src/parse/parser.cpp:332](../src/parse/parser.cpp#L332)) and `at_declaration_start` (line 371) are true at `at_macro_type`.
    - `parse_explicit_type_specifier` ([src/parse/parse_decl.cpp:905](../src/parse/parse_decl.cpp#L905)), before the `Named` case at line 922: at a macro call with a typed answer, make the `TypeKind::Macro` type and step past its `)`; with `force_type_name` and an answer without a type, `fatal` with the message of `## Architecture Decisions`.
    - In the argument loop of a call ([src/parse/parse_expr.cpp:297](../src/parse/parse_expr.cpp#L297)) whose callee is a bare name that `names_function_macro` gives, set each argument's `macro_arg_text` from the tokens it spans.
    - `parse_block_item` ([src/parse/parse_stmt.cpp:48](../src/parse/parse_stmt.cpp#L48)): before `parse_statement()`, take the oracle's answer for a macro call at the item's first token; set `Stmt::macro_answer` when the statement is an expression statement whose expression is a call of that name and the answer declares something.

    Check: a scratch file with `vec.h` (`struct vec_int { int n; };`, `#define VEC(T) struct vec_##T`) and `VEC(int) v; VEC(int) *p = &v; p.nope;` reports that `struct vec_int` has no member `nope`.

9. **The resolver** ([src/sema/resolve.cpp](../src/sema/resolve.cpp)):
    - `resolve_base` (line 196): `TypeKind::Macro` resolves `type->name` with `resolve_value_name`.
    - `resolve_stmt` (line 1028): after `resolve_expr(stmt->expr)`, for `stmt->macro_answer`, push a `CName` per declared name into `_module.c_locals` (type, the module's file, the statement's line and column) and put `LocalRef{.c_name = …}` into `_locals.back().names`.
    - `resolve_value_name` (line 586): a local with `c_name` sets `path.c_decl` instead of `path.local`.
    - In `resolve_expr`'s argument loop (line 975), after the callee: when it is bound to a `CName` with `function_like` and a non-empty `uses`, set `dropped` on each argument whose flag is false (an argument past the parameters takes the last flag) and skip resolving it.
    - Delete plan 1's row-6 shape test, `BlockScope::c_declared` and its read in `check_bound`.

    Check: `grep -n c_declared src/sema/resolve.cpp` finds nothing; a scratch `DECLARE_COUNTER(hits); hits.x;` reports `.x` on `int`.

10. **The checker.**
    - `lower_base` lowers `TypeKind::Macro` to `with_quals(macro_type, quals)`, unknown when null.
    - Add `src/sema/check_macros.cpp` with `Checker::macro_call_type`, as `## Architecture Decisions` and `## Internal Structure` say: the argument texts, the Cove tag definitions (`TagInfo::fields`, or `TypeTable::instance_fields` for an instance; an enum's base through `lower_type`), the snippet, then `_program.c_reader->ask(…).value`, else the unknown type.
    - In `call_type` ([src/sema/check_expr.cpp:659](../src/sema/check_expr.cpp#L659)), the argument loop skips a `dropped` argument. After it, a callee bound to a `CName` with `function_like` returns `macro_call_type`, except when the call is `_statement`'s whole expression. `macro_call_type` writes a dropped argument as its `macro_arg_text`, and records each call it leaves untyped, with its reason, in `_untyped_calls`.
    - Call `note_untyped_call` where the object of `.` or `?.`, the receiver of a method call and the left operand of `??` has the unknown type: in `member_type`, `member_call_type`, `chain_type` and `coalesce_type`. It strips parentheses and warns only for an operand `_untyped_calls` holds, with the messages of `## Architecture Decisions`.
    - Add `check_macros.cpp` to the build's sources if the Makefile lists them.

    Check: `C_CALL(1).nope` in `tests/diagnostics/c_header_macros/low.cove` now reports `.nope` on `int`.

11. **The backend.** `unqualified_base_text` ([src/backend/c_printer.cpp:661](../src/backend/c_printer.cpp#L661)) prints `macro_text`, and `expr_text` prints a `dropped` argument as its `macro_arg_text`. Check: step 8's scratch file builds and its `.c` holds `struct vec_int` through `VEC(int)`.

12. **Unused imports** ([src/sema/unused_imports.cpp](../src/sema/unused_imports.cpp)): the walk passes each identifier of a `TypeKind::Macro` type's arguments to `word`, as `attribute_words` (line 251) does for attribute arguments, every identifier of a dropped argument's `macro_arg_text`, and every identifier of `Module::skipped_tokens` too.[^unused] Check: an import used only by an `#ifdef` of a line the build skips is not reported.

13. **Extract** ([src/sema/extract.cpp:382](../src/sema/extract.cpp#L382)): `function_refusal` refuses "The selection holds a preprocessor line." when an entry of `module.directive_lines` starts within the selection's lines, which covers conditionals the build dropped; the `GroupKind::Directive` test in `jump_refusal` goes. Check: `tests/project/test_extract.sh`'s `#ifdef NEVER` case still refuses.

14. **Index and editor.**
    - `write_index` ([src/sema/index.cpp:730](../src/sema/index.cpp#L730)) writes, after the `scope` lines, `skip\t<file>\t<first line>\t<last line>` per run of `Module::skipped` that holds a line.
    - `editors/vscode/index.js`: `parseIndex` reads them into each file's `skips`.
    - `editors/vscode/rename.js`: `preprocessorWords` takes the file's skips and also offers each whole word on those lines as an edit to confirm; `signature.js` passes them too.
    - `tests/project/test_vscode.sh`: `parseIndex` of a `skip` line, and `preprocessorWords` over a skipped line.

    Check: `bash -e tests/project/test_vscode.sh` in a fixture copy passes.

15. **Tests.**
    - Add `tests/run/macro_calls/` (`main.cove`, `shapes.h`, `expected.txt`): the run rows of `## Expected Behaviour`.
    - Add `tests/diagnostics/macro_calls/` (`main.cove`, `shapes.h`, `expected.txt`) and `tests/diagnostics/bit_precise_complex/` (`main.cove`, `bits.h`, `expected.txt`): the diagnostics rows. Write each `expected.txt` by reading cove's output line by line against the rows, in the order cove prints them.
    - Add `tests/diagnostics/dropped_arguments/` (`main.cove`, `flags` `--release`, `expected.txt`) and `tests/diagnostics/dropped_arguments_debug/` (`main.cove`, `expected.txt`): the dropped-argument rows, with a struct whose member exists only `#ifndef NDEBUG`.
    - Add `tests/diagnostics/conditionals_unavailable/` (`main.cove`, `flags` `--cc cove-no-such-compiler`, `expected.txt`).
    - Add `tests/errors/file_scope_macro_call/` (`main.cove`, `shapes.h`, `expect`).
    - Add `tests/project/test_unseen_c.sh`: the project rows.
    - In `tests/diagnostics/unused_imports/`, add an import whose only use is a word on a line an `#ifdef` skips, which is not reported, and keep `expected.txt`.
    - Update, each for the reason given:
        - `tests/run/unknown_types/main.cove`: the comment of line 1 and of `FIRST`; `FIRST(nodes)->value` becomes `FIRST(nodes).value`, the macro's result being typed; output unchanged.
        - `tests/diagnostics/c_header_macros/low.cove:17` and `consts.h`'s `C_CALL` comment: a function-like macro is typed by its expansion; `expected.txt` gains `low.cove:17:15: error: '.nope' needs a struct or union, but the operand has type 'int' (spec 4.1)` (check the column).
        - `tests/diagnostics/generics_bodies/expected.txt:39`: `Box<_BitInt(8)>` is accepted; delete the line.
        - `tests/diagnostics/builtin_impls/expected.txt:5`: the impl message's new wording.
        - Plan 2's `tests/diagnostics/module_c_visibility/`: the `OWN_LATE` row no longer errs, as the `#if 1` block is decided; delete its line from `expected.txt` and move the row's comment.
        - Plan 1's `tests/diagnostics/checked_names/main.cove`: the `VEC(int) *v` comment says `v` is declared.

16. **Documents**, as `## Documentation Impact` lists them.

17. **The suite.** Run `make test` through the guarded wrapper, one heavy run at a time. A new failure is one of two kinds. It may be a file that relies on Cove reading a branch the build skips, or on a macro call being untyped, which this plan exists to find: fix the file and list it in `## Implementation Notes`. Or it is a case this plan's rules get wrong: stop and report it, without adding a rule for it.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/lex/lexer.h`, `src/lex/lexer.cpp` |
| Modify | `src/parse/ast.h`, `src/parse/parser.h`, `src/parse/parser.cpp`, `src/parse/parser_internal.h`, `src/parse/parse_decl.cpp`, `src/parse/parse_stmt.cpp` |
| Modify | `src/program.h`, `src/main.cpp` |
| Modify | `src/sema/types.h`, `src/sema/types.cpp`, `src/sema/c_headers.h`, `src/sema/c_headers.cpp` |
| Modify | `src/sema/collect.h`, `src/sema/collect.cpp`, `src/sema/collect_impls.cpp`, `src/sema/impls.cpp` |
| Modify | `src/sema/resolve.cpp`, `src/sema/names.cpp` |
| Modify | `src/sema/check.cpp`, `src/sema/check_internal.h`, `src/sema/check_expr.cpp`, `src/sema/check_type.cpp` |
| Create | `src/sema/check_macros.cpp` |
| Modify | `src/sema/unused_imports.cpp`, `src/sema/extract.cpp`, `src/sema/index.cpp` |
| Modify | `src/backend/c_probe.h`, `src/backend/c_probe.cpp`, `src/backend/emit_c.h`, `src/backend/emit_c.cpp`, `src/backend/c_printer.cpp` |
| Modify | `Makefile`, only if it lists source files |
| Modify | `editors/vscode/index.js`, `editors/vscode/rename.js`, `editors/vscode/signature.js` |
| Create | `tests/run/macro_calls/main.cove`, `shapes.h`, `expected.txt` |
| Create | `tests/diagnostics/macro_calls/main.cove`, `shapes.h`, `expected.txt` |
| Create | `tests/diagnostics/bit_precise_complex/main.cove`, `bits.h`, `expected.txt` |
| Create | `tests/diagnostics/dropped_arguments/main.cove`, `flags`, `expected.txt`; `tests/diagnostics/dropped_arguments_debug/main.cove`, `expected.txt` |
| Create | `tests/diagnostics/conditionals_unavailable/main.cove`, `flags`, `expected.txt` |
| Create | `tests/errors/file_scope_macro_call/main.cove`, `shapes.h`, `expect` |
| Create | `tests/project/test_unseen_c.sh` |
| Modify | `tests/run/unknown_types/main.cove`; `tests/diagnostics/c_header_macros/low.cove`, `consts.h`, `expected.txt`; `tests/diagnostics/generics_bodies/expected.txt`; `tests/diagnostics/builtin_impls/expected.txt` |
| Modify | `tests/diagnostics/module_c_visibility/own.cove`, `expected.txt` (plan 2's); `tests/diagnostics/checked_names/main.cove` (plan 1's); `tests/diagnostics/unused_imports/main.cove`; `tests/project/test_vscode.sh` |
| Modify | `docs/spec.md`, `docs/rationale.md`, `docs/from-c.md`, `docs/build.md`, `docs/editors.md`, `README.md` |
| Modify | `ARCHITECTURE.md`, `CLAUDE.md` |
| Create | `.agents/ssot/macro-calls.md`, `.agents/ssot/bit-precise-and-complex-types.md` |
| Modify | `.agents/ssot/README.md`, `c-headers.md`, `preprocessor.md`, `auto-deref.md`, `parsing.md`, `checked-names.md`, `editor-refactoring.md`, `editor-index.md` |

---

## Expected Behaviour

`shapes.h`, shared by the run and diagnostics tests:

```c
#ifndef SHAPES_H
#define SHAPES_H
struct vec_int { int n; int *items; };
#define VEC(T) struct vec_##T
#define FIRST(list) ((list)[0])
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#define MAKE_DIV() div(17, 5)
#define DECLARE_COUNTER(name) int name = 0
#define DECLARE_FN(name) int name(void) { return 1; }
#define STATEMENT(x) do { (void)(x); } while (0)
#endif
```

**Conditionals**

| Code | Result | Test |
|---|---|---|
| `#ifdef NEVER` `int pick() { return 1; }` `#else` `int pick() { return 2; }` `#endif`; `pick()` | no "defined twice"; returns 2 | run |
| `#ifdef NEVER` `nope(1, 2, 3);` `#endif` in a body | no diagnostic: the build skips it | diagnostics |
| `#ifdef NEVER` `int helper() { return 1; }` `#endif`, then `helper()` | `'helper' is not declared (spec 2.4)` | diagnostics |
| a struct member under `#ifndef NDEBUG`, used under `#ifndef NDEBUG` and in an `assert` outside it | debug and `--release` builds both pass, unchanged | std (`arena.cove`) |
| `assert((char *)p == self._last);`, `_last` only `#ifndef NDEBUG`, under `--release` | no diagnostic: the expansion drops the argument | diagnostics (`dropped_arguments`) |
| the same in a debug build | checked, no diagnostic; `assert(self._lsat > 0);` beside it reports `'struct Arena' has no member named '_lsat'` | diagnostics (`dropped_arguments_debug`) |
| `NAME(any tokens at all)`, `#define NAME(x) #x` | no diagnostic | diagnostics (`dropped_arguments`) |
| `FIRST_OF(1, nope)`, `#define FIRST_OF(a, b) (a)` | no diagnostic | diagnostics (`dropped_arguments`) |
| `#ifdef NEVER` around a function, with `--cc cove-no-such-compiler` | `error: Cove needs the C compiler to tell which lines '#if' keeps, and 'cove-no-such-compiler' could not be started (spec 2.4)` | diagnostics (`conditionals_unavailable`) |
| the fixture's `net/greet.cove` (`#ifndef GREETING` `#define GREETING "hello"` `#endif`) | its `.c` holds `#define GREETING "hello"` and no `#ifndef`; `--cflag '-DGREETING="hi"'` prints `hi from greet` | project |
| a second `cove build` of an unchanged program | no `-E` run: `cove-c-kept.cache` answers (its time stamp unchanged) | project |
| an import whose only use is a word on a skipped line | not reported unused | diagnostics (`unused_imports`) |
| `cove check --index` of a file with a skipped run | a `skip` line with its first and last line | project |
| rename in VS Code of a function also named on a skipped line | that word is an edit to confirm | `test_vscode.sh` |

**Macro types and declarations**

| Code | Result | Test |
|---|---|---|
| `VEC(int) v = { 3, nullptr }; VEC(int) *p = &v;`, `p.n` | `p->n`, 3 | run |
| `static VEC(int) *current;`, `struct Holder { VEC(int) *items; }`, `int count(VEC(int) *v) { return v.n; }` | declarations; `h.items.n` is `h.items->n` | run |
| `(int)sizeof(VEC(int))` | 16 | run |
| `p.nope` | `'struct vec_int' has no member named 'nope'` | diagnostics |
| `DECLARE_COUNTER(hits); hits += 2;` | `hits` is 2 | run |
| `DECLARE_COUNTER(hits); hits.x;` | `'.x' needs a struct or union, but the operand has type 'int' (spec 4.1)` | diagnostics |
| `STATEMENT(1);` | no diagnostic | diagnostics |
| `DECLARE_FN(one);` at file scope | `'DECLARE_FN(one)' does not name a type, and Cove does not read the declarations a macro call expands to outside a function body; put the call in a header and import it with 'import c' (spec 2.4)` | errors |

**Macro values**

| Code | Result | Test |
|---|---|---|
| `Node *nodes[1] = { &n }; FIRST(nodes).value` | 5: `FIRST(nodes)` is a `Node *` | run |
| `MAKE_DIV().rem` | 2 | run (`unknown_types`) |
| `MAX(1, 2.5).x` | `.x` on `double` | diagnostics |
| `isdigit('1').x` with `import c "ctype.h"` | `.x` on `int` | diagnostics |
| `offsetof(struct Pair, b).x` | `.x` on `unsigned long` | diagnostics |
| `C_CALL(1).nope` | `.nope` on `int` | diagnostics (`c_header_macros`) |
| `MAX(lenght, 0);` | no diagnostic: plan 1's row 5 leaves `lenght`, and the statement's value is not asked | diagnostics |
| `CAT(a, b).x`, `#define CAT(a, b) a##b`, a local `ab` | warning `Cove cannot tell the type of this call of 'CAT', so '.x' is printed as written: with stand-ins for its arguments, C reports "use of undeclared identifier 'ab'" (spec 2.4)` | diagnostics |
| `(void)CAT(a, b);` | no diagnostic: nothing needs its type | diagnostics |
| `MAX(x, y).v` in a generic body with `T x, T y` | warning `…: an argument's type depends on 'T' (spec 2.4)` | diagnostics |
| `T bigger<T>(T x, T y) { return MAX(x, y); }` | no diagnostic: not asked in a generic body with a `T` argument, and nothing needs its type | diagnostics |
| `SAME(pa)?.value ?? -1` | unchanged output | run (`null_safe`) |
| a second `cove check` of `tests/diagnostics/macro_calls` | the same diagnostics, `cove-c-macros.cache` not rewritten | project |

**Bit-precise and complex types** (`bits.h`: `_BitInt(24) bits_get(void); double _Complex z_get(void);`)

| Code | Result | Test |
|---|---|---|
| `_BitInt(24) a = 1; (a + 1).x` | `.x` on `int` | diagnostics |
| `unsigned _BitInt(64) u = 1; long l = 1; (u + l).x` | `.x` on `unsigned long` | diagnostics |
| `_BitInt(128) w = 1; (w * 2ul).x` | `.x` on `_BitInt(128)` | diagnostics |
| `_BitInt(8) s = 1; (s + s).x` | `.x` on `_BitInt(8)` | diagnostics |
| `bits_get().x` | `.x` on `_BitInt(24)` | diagnostics |
| `double _Complex z = z_get(); (z * 2.0f).x` | `.x` on `double _Complex` | diagnostics |
| `I.x`, `cabs(z).x` with `import c "complex.h"` | `.x` on `float _Complex`, on `double` | diagnostics |
| `Box<_BitInt(24)> box;` | no diagnostic | diagnostics |
| `_BitInt(n) bad;` | `the width of '_BitInt' must be a decimal literal, as in '_BitInt(24)' (spec 7.1)` | diagnostics |
| `_BitInt(1) one;` | `a signed '_BitInt' needs at least 2 bits (spec 7.1)` | diagnostics |
| `impl double _Complex { }` | the impl error, naming `_BitInt` and `_Complex` as left out (spec 3.8) | diagnostics |
| `less<double _Complex>(z, z)` with `bool less<T: ops::Ord>(T a, T b)` | the bound error (spec 8.7) | diagnostics |
| `double _Complex z = 3.0 + 4.0 * I; cabs(z * 2.0)` | 10.0 | run |

---

## Verification

- `make` builds, with clang-tidy as the gate. `make test` through the guarded wrapper passes, with the tests above.
- `grep -rn 'c_declared\|is_skipped\|kept_in_place\|OwnLineInPlace\|clang_getSkippedRanges\|read_c_headers' src/` finds nothing.
- `grep -rn '^#\s*if' build/debug/c/*.c` after the fixture's build finds only copy and instance guards (`#ifndef …__copy__`, `#ifndef …__instance__`), no line of a `.cove` file.
- In VS Code, `VEC(int) *p = …;` then `p.` completes `n` and `items`; hovering `FIRST(nodes)` shows `Node *` (manual).
- A typo inside an inactive `#ifdef` block shows no diagnostic, and the same typo after `#endif` shows one (manual).
- Size: `git diff -U0 feature/module-c-visibility -- src/ | grep -E '^[+-]' | grep -vE '^(\+\+\+|---)' | grep -vE '^[+-]\s*($|//|/\*|\*)'` lists the counted lines. The `+` lines minus the `-` lines must stay at or below 505, and all `+` lines minus all `-` lines, comments and blank lines included, near 790.

---

## Documentation Impact

- `docs/spec.md`:
    - 2.4, first bullet: "A function-like macro, or an object-like one whose expansion is not an expression (a type, a keyword, nothing), has no Cove type." becomes the rule for macro calls: a call of a function-like macro is, as the module's C file reads it, a type, a statement that declares names, or an expression with the type C gives it, each argument standing for a value of its Cove type. Give the examples of `## Architecture Decisions`. A call that names a type is printed as written. An argument the expansion drops in this build, as `assert`'s under `NDEBUG`, a stringized or a pasted one, is not resolved or checked. A call C cannot type keeps no Cove type, and a warning says so where `.`, a method call, `?.` or `??` needs its type. Where only a type may come, a call that names none is an error.
    - 2.4, the "Macros are a C feature" bullet: `.` auto-derefs a function-like macro's result too (`FIRST(nodes).value`). The "no Cove type … needs `->`" sentence goes.
    - 2.4, the `#define, #if and friends` bullet: a file's conditionals are decided by the configured C compiler with the build's flags; Cove reads only the lines it keeps and prints them without the conditionals.
    - 7.1, new rows: "`_BitInt(N)` takes a decimal literal width | `_BitInt(BITS)` must be `_BitInt(24)`"; "A file's `#if` lines are decided before Cove reads the file (2.4) | code in a branch the build skips is not checked"; "A function-like macro call where only a type may come must name one (2.4) | a file-scope call that expands to declarations goes into a header read with `import c`".
    - 7.10's "Elsewhere" bullet, or a sentence after it: `_BitInt(N)` and the complex types are arithmetic built-in types with C23's conversions; they may be type arguments (8.3) and meet the operator traits as C defines their operators, complex ones without `Ord` (8.8); no impl attaches to them (3.8).
    - 8.3's table: `_BitInt(N)` leaves the error row.
- `docs/rationale.md`: a section "Macro calls and conditional code" after plan 1's "Checked names and calls": what, Cove beside its generated C (`VEC(int) *p`, `FIRST(nodes).value`, an `#ifdef` pair), why (the C compiler and libclang already know; guessing from tokens cannot), cost (one `-E` run per check when conditionals change, one libclang parse per context with new questions, the caches), not chosen (the footnotes' alternatives).
- `docs/from-c.md`, line 67: function-like macros are typed by their expansion and `.` auto-derefs their results; `#if` around declarations works as in C. C-patterns rows: a macro that names a type (`VEC(int) *p`), a statement macro that declares (`DECLARE_COUNTER(hits)`), `#ifdef` around alternative definitions.
- `README.md`, line 66: "with typed macros, function-like ones included, and methods on C structs".
- `docs/build.md`:
    - The cache paragraph (line 628): `cove-c-macros.cache` keeps libclang's answers for macro calls, `cove-c-kept.cache` the C compiler's for conditionals.
    - The Checking section: a check runs the C compiler with `-E` when a file's conditionals changed.
    - The index section (line 285 and the lines list): `skip` lines.
    - Line 102: names in lines the build skips are not read.
- `docs/editors.md`: rename and change signature offer words on lines the build skips as edits to confirm, like preprocessor words (line 82); the limits (line 372): Find All References and the outline miss code in lines the build skips.
- `ARCHITECTURE.md`:
    - Item 2: `drop_skipped_lines`, `TypeKind::Macro`, `Parser::at_macro_type`, `macro_call_text`, `Stmt::macro_answer`, `TypeOracle::macro_call`.
    - Item 3: C locals (`LocalRef::c_name`, `Module::c_locals`); plan 1's rows 4 and 6 and `c_declared` gone; plan 2's kept-in-place rule gone.
    - Item 4: `check_macros.cpp`, `macro_call_type`, the stand-ins; bit-precise and complex arithmetic (`integer_order`), `SemType::bits`.
    - Item 5: `decide_conditionals`, `ProbeCache`, no conditional of a `.cove` file in the generated C, `TypeKind::Macro` printing.
    - Item 6: `CReader`, `ask`, `question_unit`, `read_answer`, `MacroAnswer`, `CName::parenthesized`, the `usr` lines, `cove-c-macros.cache`, complex and `_BitInt` from libclang.
    - Item 7: the order in `generate_c`.
    - Item 9: the `skip` lines in `index.js`, `rename.js` and `signature.js`.
- `CLAUDE.md`: stage 2, "…in two passes, over the lines the C compiler keeps"; stage 6, "…with visibility, typed macros, macro calls answered by libclang, and a cache".
- `.agents/ssot/macro-calls.md` (new): the user decision of item 1 for macro calls, this plan's choices about them as plan choices, and the known gaps of `## Non-Goals` that concern them; a line in `README.md`.
- `.agents/ssot/bit-precise-and-complex-types.md` (new): the same for the two kinds; a line in `README.md`.
- `.agents/ssot/preprocessor.md`: the conditionals decision and its plan choices (the marker probe, the error when the compiler cannot run); plan 2's "up to the first `#if` block with Cove code" choice goes; the gap that libclang reads the file's own lines its own way.
- `c-headers.md`: the last gap keeps only what `## Non-Goals` leaves; the second (transitive `size_t`) as plan 2 rewrote it, checked.
- `auto-deref.md`: the decision line says function-like macro results are typed and auto-deref, since 2026-11-30; the `README.md` line changes with it.
- `parsing.md`: the gaps of a qualified macro type (`m::VEC(int)`) and of object-like macros that expand to specifiers (`#define CONST const`).
- `checked-names.md` (plan 1's): rows 4 and 6 gone.
- `editor-refactoring.md`: rename and change signature confirm words on skipped lines.
- `editor-index.md`: the `skip` lines.

---

## What Later Plans Build On

- **The model.** Every stage after `decide_conditionals` sees only the lines the build compiles; `Module::skipped` and `Module::skipped_tokens` keep what it dropped. `CReader::ask` answers any C question about a module's C file, cached; `MacroAnswer` holds a type, declarations or a value.
- **`checked-macro-calls`** removes plan 1's row 5. `CName::uses` already says which arguments the expansion keeps as tokens; it can work out, through `ask`, in what role each kept one is used (an expression, a member name, a type). It also checks argument counts, and the macros of a header that collide with Cove names.
- **`editor-accuracy`** can fade the `skip` lines, show "not compiled in this build" on hover there, and use the macro call types the index now carries.

---

## Potential Challenges

- **`-E` output is large** with system headers (some hundred kilobytes per module); it goes to a log file read once, scanned for the markers only.
- **A marker in a macro's replacement** cannot occur: markers are reserved names and stand on their own lines, after a preprocessor line and before the next.
- **The preamble needs the same prefix bytes** in every question of a context; build `context_source` once per context and append the prelude and the snippet after it.
- **`clang_reparseTranslationUnit` can fail**; then dispose the unit and parse the whole text again, as for another context.
- **A question that defines a struct** (a macro type that expands to a struct body) defines it in that parse only; each question is its own parse, so two never clash.
- **An answer read from the cache** names header tags by the header cache's index, which only holds while that file is the one this run read; the answers file's second line ties them together.
- **Cold test runs** pay one libclang parse per context with a question, about 40 ms, and one `-E` run per program with conditionals, about 20 ms; the suite's programs ask almost none, since std's `assert` is parenthesized and its asserts are statements. `std::string`'s `offsetof` in a `static_assert` asks one value question per cold build of a program that imports it.
- **The fixture's `greet.cove`** holds `#ifndef GREETING`; every project test now runs the `-E` probe once per cold build.

---

## Critical Files

- [src/sema/c_headers.cpp](../src/sema/c_headers.cpp): `HeaderReader::parse`, `type_macros` (the precedent for questions), `record`, `tag_of`, `convert_unqualified`, `write_type`, `read_type`, `write_entries`, `read_entries`, `read_c_headers`.
- `src/backend/c_probe.cpp` (added by checked-names-and-calls): `probe_c_names` and its cache, the precedent for `decide_conditionals`; [src/backend/cc.cpp:266](../src/backend/cc.cpp#L266) for `run_process`.
- [src/parse/parser.cpp](../src/parse/parser.cpp) and [src/parse/parse_decl.cpp](../src/parse/parse_decl.cpp): `path_names_type`, `at_type_name_start`, `at_declaration_start`, `parse_explicit_type_specifier`, `parse_typeof_specifier` (the precedent for the macro type).
- [src/sema/resolve.cpp](../src/sema/resolve.cpp): `resolve_base`, `resolve_stmt`, `resolve_value_name`, `find_local`, `BlockScope`; plan 1's `check_bound`; plan 2's `find_hoisted_directives`.
- [src/sema/types.cpp](../src/sema/types.cpp): `integer_rank`, `promoted`, `common_arithmetic`, `spelled`, `mangled_type`; the 128-bit integers (spec 7.10) as the precedent.
- [src/sema/check_expr.cpp:659](../src/sema/check_expr.cpp#L659): `call_type`; [src/sema/check_type.cpp](../src/sema/check_type.cpp): `lower_base`, `unusable_type_argument`.
- `plans/checked-names-and-calls.md` and `plans/module-c-visibility.md`: the model this plan builds on, and the parts it deletes.

---

## Non-Goals

- **The rest of checking macro arguments** (plan 1's row 5: the role of a kept argument), **argument counts, and header macros that collide with Cove names**: `checked-macro-calls`.
- **A macro whose expansion selects what it uses by its arguments' tokens** (`CAT(SEL_, a)(b)`, `__VA_OPT__` on an empty argument): `uses` is computed with markers, so an argument such a call drops may still be checked.
- **Declarations a macro call expands to outside a function body**: an error that says to put the call in a header. Reading them needs the call in the module's C file, which is read before the parser finds the call.
- **Typedefs and tags a macro call statement declares** in a block: not read; only variables and functions are.
- **A macro type that defines a struct without a tag** (`#define VEC(T) struct { T *items; }`) is one type per distinct call text to Cove, while each use is its own type in C; the C compiler reports an assignment between two of them. Such an answer is not cached across runs either.
- **A qualified macro call as a type** (`m::VEC(int) *p`): read as an expression, as today.
- **A call C cannot type with Cove's stand-ins** (an argument pasted into a name, as in `CAT(a, b)`, one used as a constant expression, one that names a local of the caller, a type parameter in a generic body) keeps the unknown type; a warning says so where its type is needed, and nowhere else. An array stand-in has one element, so a result that depends on an array argument's size may differ.
- **The file's own preprocessor lines as libclang reads them**: libclang still decides the file's conditionals itself for its own names. Where clang and the configured compiler decide differently (`#ifdef __clang__`), a macro the file defines there may be known to Cove and not to C, or the reverse; this is the existing gap that libclang is not the configured compiler.
- **Object-like macros that expand to specifiers** (`#define CONST const`, `#define API __attribute__((…))`): still a parse error where used; recorded in `parsing.md`.
- **The extended floating types** (`_Float16`, `__float128`, `__bf16`), `_Decimal32` and friends, and GNU complex integers: still unknown.
- **`BITINT_MAXWIDTH`**: a width beyond the C compiler's limit is reported by it. gcc 13 has no `_BitInt`, so a program using it needs gcc 14 or clang.
- **Editor work beyond rename and change signature**: fading skipped lines, references and completion in them, hovers that explain a macro call's type: `editor-accuracy`.

---

## Notes

[^budget]: Estimate by step, in code lines added (removed):
    - moves: 2;
    - data: 32 (`SemType`, `TypeTable`, predicates, `Module`, `Program`, `Type`, `LocalRef`, `Stmt`, `CName`, `MacroAnswer`, the switch cases);
    - bit-precise and complex types: 67 (10): `integer_order` and the common type 20 (8), complex 8, `promoted` 2, `describe_type`, `spelled` and `mangled_type` 10, `c_declaration` 3, `lower_base`'s width 10, libclang 10, the cache's `bits` 2, `allowed_type` and the traits 2 (2 for `unusable_type_argument`);
    - `drop_skipped_lines`: 15;
    - the conditionals probe: 58 (4): `ProbeCache` 10 (4), `decide_conditionals` 40, markers 4, `generate_c` 4;
    - what the probe replaces: (30): plan 1's skipped runs, cache lines, `is_skipped`, row 4 and the count test 21, plan 2's kept-in-place rule, its message and the conditional blocks 18, minus 9 already counted in the probe's lines;
    - `CReader`: 135: the class and `read` 18, `context_source` 4, `question_unit` 16, `read_answer` 25, `_question_tags` 4, `ask` and `macro_call` 12, `parenthesized` 12, `usr` lines 6, the answers file 38;
    - the parser: 51 (`ModuleTypeOracle::macro_call` 12, `macro_call_text` 10, `at_macro_type` 8, the type specifier and its error 12, the two starts 2, `macro_answer` 5, the interface 2);
    - the resolver: 17 (16): the macro type 3, C locals 14; row 6 and `c_declared` removed;
    - the checker: 66: `check_macros.cpp` 58, `lower_base` 2, `call_type` 3, declarations 3;
    - the backend: 3; unused imports: 9; extract: 5 (1); the index: 6;
    - dropped arguments: 60: the probes and parameter counts in `type_macros` 14, the scan of the expanded text 12, `record` and the cache 4, `names_function_macro` 4, the parser's argument texts 6, the resolver 8, the checker 4, the backend 2, the two `Expr` fields 2, unused imports 2, the declarations 2;
    - cannot tell: 37: `problem` read from the snippet's first error 8, its field and cache line 4, `_untyped_calls` and the reasons 10, `note_untyped_call` and its four calls 12, declarations 3.

    About 563 added and 61 removed, 502 net. Each piece is information a decision needs. Without the compiler's conditionals, the frontend would check code the build skips and miss what it keeps. Without the raw question, `VEC(int) *p` stays a product and `DECLARE_COUNTER(hits)` a false "not declared". Without the value question, `.` on a macro's result cannot auto-deref. Without the answers cache, every check of a program that imports `std::string` would parse a context again for its `offsetof`. Without the width, two `_BitInt` types would be one.

[^compiler-decides]: Plan 1 reads libclang's skipped ranges. libclang is clang, so `#ifdef __clang__` and `#if __GNUC__ >= 13` differ from gcc, and dropping code by its answer could drop what gcc compiles: the backend could not print code the parser never read, and the program would silently lose it. The user ruled in plan 1 that the C compiler is the authority. The markers ask exactly what the build compiles, with its flags and the headers of the module's C file, in one process for every module, as plan 1's names probe does. Rejected: evaluating `#if` expressions in Cove, which repeats the preprocessor and still needs every header's macros; passing gcc's predefined macros to libclang with `-undef`, which makes headers take gcc-only paths that clang cannot parse.

[^drop-conditionals]: Once the compiler has decided, the generated C prints exactly what the frontend read, so the C compiler compiles exactly what Cove checked, also in a copy of an exported `inline` body that another translation unit includes, where the condition might read otherwise. Keeping the conditional lines in the C would need plan 2's rule for blocks that hold Cove code, and copies would be checked one way and compiled another. Dropping them lets plan 2 move every own line to the top. Plan 1's row 4 and its count test existed only because names on skipped lines reached the resolver and the checker; they no longer do.

[^cannot-tell]: Plan 1's names probe only warns when the compiler cannot be asked, because the names stay as they were. Here the frontend cannot know which code the program has, and no build can run without the compiler, so an error is the honest answer. Programs without a conditional around their own lines never run the probe.

[^macro-questions]: libclang already preprocesses and types the module's C file, so it is asked rather than guessed from tokens. Rejected: expanding macros in Cove from their definitions' tokens, which repeats the preprocessor and meets reserved internals (`__isctype`, `__ctype_b_loc`) that Cove leaves untyped; reading the types of the generated C after it is printed, which comes too late, since printing needs the types for auto-deref, and would need the checker run again; a second run of the whole check after the questions, which costs a full check per nesting level of macro calls.

[^preamble]: The checker can only ask after it has checked a call's arguments, so value questions cannot be batched without checking again. A precompiled preamble makes a question after the first cost the snippet's parse, a few milliseconds, instead of the headers' 30 to 40. One unit is kept at a time, so memory stays that of one parse; the parser, the resolver and the checker each go module by module, so a stage rarely returns to a context.

[^parenthesized]: Without it, every `assert(...)` statement in std's containers and arenas would be a raw question on each cold build, and the test suite builds cold. The fact is exact: a C declaration never starts with `(`, and a type name never does either, so such a call is an expression whatever its arguments.

[^raw-text]: A type-producing macro pastes or places its arguments in C syntax, so its arguments are C tokens: the probe and the generated C both see the text as written, and agree. Lowering them as Cove would print `VEC(struct main__Point)`, which pastes to `struct vec_struct main__Point`. A Cove name in them is not lowered; where that is wrong, libclang finds no type, the C compiler reports it, and the parser reads the call as it does today.

[^non-type-error]: Today `DECL(three);` at file scope is read as a variable `three` of type `DECL` and printed as `DECL main__three;`, which is wrong. Reading what such a call declares would need it in the module's C file, which libclang reads before the parser can tell a macro call from a declaration with a parenthesized declarator, and in place in the generated C, where plan 2's moved own lines would change its expansion. A header read with `import c` gives the same declarations, typed and checked.

[^declares]: Plan 1's row 6 left names after `X * name` unchecked, and any other declaration a macro makes, `DECLARE_COUNTER(hits)`, became a false "not declared" error, which plan 1's ruling forbids. The answer gives the names and types C declares, so they are bound like locals and typed. The raw text may name the caller's locals, which the probe lacks; libclang still declares the names, and gives an invalid declaration the unknown type.

[^stand-ins]: An argument the checker has typed stands for a value of that type, which is what C's typing of the expansion depends on; its text could hold Cove syntax (`p.x` through a pointer, `geo::f()`) that C does not read. Literals stay as written, since a macro may concatenate a string or need a constant. A name nothing binds stays as written, since plan 1 leaves it to C, as a member name of `offsetof`. Cove types are defined in the snippet because a macro may name their members or size them. A value of an expression statement's own call is never used, so it is not asked. Rejected: asking once per macro rather than per call, which cannot type `MAX` or `FIRST`, whose type depends on their arguments.

[^answers-cache]: A value question is not known before checking, so the answers cannot join the header cache, which is written before. Tags are named by the header cache's index rather than by name, because an unnamed struct such as `div_t`'s has no name to find it by, and the index holds while the header cache does, which the second line checks. The `usr` lines let a question's parse reach the same `TagInfo` for such a struct after a run that read the header cache. Answers are kept until the header cache changes, which happens whenever a header or a file's preprocessor lines change.

[^bitint]: Cove modelled the complex kinds as built-in types already, but outside arithmetic, and `_BitInt(N)` without its width, so `_BitInt(8)` and `_BitInt(64)` were one type. C23 6.3.1.1 ranks a bit-precise type above every standard type of less width and below the standard types of its width, and excludes bit-precise types from the integer promotions. The current `same_width` rule (`long long` beside `unsigned long`) is the general rule's case where the higher-ranked signed type is not wider.

[^bitint-literal]: The checker reads no integer constant expressions; a vector's lane count follows the same rule (spec 7.11, `decimal_count`). A width from a macro or an expression would need its value, which neither the frontend nor libclang's types give it.

[^bitint-type-args]: Spec 8.3 rejected `_BitInt(N)` because the frontend could not see its type: with one `SemType` for every width, two copies would have had one name. With the width in the type, a copy's name and its C spelling are exact. The mangled forms avoid the `__` that `unsigned _BitInt` and `double _Complex` would give with their spaces replaced, since `__` separates mangled parts.

[^size-t]: Plan 1's `Program::c_type_names` made `size_t *p` a declaration; plan 2 replaces it by the module's own C file, which includes the lower module's header, so the typedef is found there (`find_in_c_file`), typed, with plan 2's warning. Under transitive visibility the spec makes a module's own header not expose a name a lower module's header included first, so the warning, which names the module that exposes it, says the truth.

[^unused]: A word on a skipped line may be the only use of an import in another build, and a word in a macro type's arguments is C text nothing resolves; both count by spelling, as plan 2 keeps for preprocessor and attribute words. Judging them as unused would tell the user to remove an import that another build needs.

[^uses]: The information C uses to drop `assert`'s argument under `NDEBUG` is the macro's expansion in this build, which libclang already reads with the build's flags. Expanding with markers and stringizing the result asks the preprocessor exactly that, and the probe is a string, so no expansion can be a C error in it. It is a property of the macro, not of a call, so one probe per macro in the probe parse that types object-like macros answers it with no question and no extra parse, and the header cache keeps it. Rejected: guarding such code in std and leaving users with the false error; asking per call, which costs a parse per distinct call and still cannot see an expansion that selects by its arguments' tokens.

[^cannot-tell-type]: These are the places where Cove's output depends on the type: `.` chooses between `.` and `->`, a method call needs the receiver's impls, `?.` and `??` need a pointer. Printing as written there without a word was the silent guess the cornerstones rule out; the warning gives the reason Cove has, libclang's own message or the type that blocks the question. A warning, not an error, since the C compiler may still accept the code. It costs a map from call to reason and one test at four places.

---

## Implementation Notes

1. **The conditionals are decided before the headers are read** (deviation, my choice pending the user's review). The plan ran `decide_conditionals` after `read_c_headers`, keyed its cache on `c_headers_digest`, and left libclang deciding the file's own `#if`s itself (`## Non-Goals`). Deciding first means every later stage, libclang's reading of the module's own lines and plan 1's names probe included, sees one file, the kept lines without the conditionals. That closes the second gap of c-headers.md the coordinator named (argument counts on lines libclang skips followed libclang's decisions): no own line is skipped any more, by anyone, and `check_call_arguments`' skipped-line test is gone; a call's declarations come from the same lines the compiler compiles. It also closes the plan's Non-Goal about libclang reading the file's own lines its own way. The cost is the cache key: the header cache's digest does not exist yet, so `cove-c-kept.cache` keeps, beside `command_key` (the compiler's words, their files' digests, the flags), the files the `-E` run included, read from its line markers (flag 1, which needs the output without `-P`), and their `files_digest`; when one module has no answer, every module with a conditional is asked again in the one run, so the list always covers every answer. `drop_skipped_lines` renumbers `Module::directive_lines` to the kept lines, which keeps `CName::directive`, the names probe's slots and `directive_chunks` consistent; `Module::skipped` holds line runs, not directive pairs, which the index writes and extract reads.
2. **The first gap of c-headers.md is not closed** (a file-scope `#include` that relies on earlier Cove declarations stops the build). It is not about `#if`: a test shows the same libclang error with and without the `#if 1` around the include. libclang reads the module's C file before the parser, so Cove declarations do not exist yet; deciding the conditionals only removes the `#if`. Closing it needs the module's own lines read a second time after collection, with the Cove declarations printed before them, a restructuring of its own; the gap's text in c-headers.md now says so.
3. **The cannot-tell error has a place**: the plan's `error: Cove needs the C compiler …` is reported at the file's first conditional, which the diagnostics harness needs (it matches located lines) and which tells the user where the question comes from. A compiler that fails without an error at a line gives `… failed with status N`.
4. **`-M` flags are left out of the `-E` run** (not in the plan): `--cflag -MP`, which tests/project/test_incremental.sh passes, makes `gcc -E` refuse to run without `-MD`. The `-M` flags only ask for dependency lists, so leaving them out changes no decision.
5. **Dropped arguments are decided by the parser** (deviation): `NAME(any tokens at all)` is no expression, so the resolver cannot be the first to know; `TypeOracle::function_macro` (the plan's `names_function_macro`, returning the `CName`) gives the parser `CName::uses`, and `parse_dropped_argument` skips a dropped argument to its `,` or `)`, only parentheses nesting, as C splits macro arguments. A dropped argument is an `Expr` of kind IntLiteral with `dropped` set, which no stage looks into; the resolver and the checker skip it and the printer prints its text. Every argument of a function-like macro call gets `macro_arg_text`, which the value question writes for a dropped one and the "argument 'p' is unknown" message names.
6. **The uses probe reads its string with `clang_Cursor_Evaluate`** rather than unescaping the literal's spelling, which gives the string's characters directly.
7. **Plan 2's in-place rule stays for body lines.** The plan deletes `Module::kept_in_place` and `NameProblem::OwnLineInPlace`, but module-c-visibility's Note 1 made hoisting stop at the first preprocessor line inside a body too, which stays true. Only the conditional-block case goes; tests/diagnostics/module_c_visibility's `OWN_LATE` row and accept.cove's `ACCEPT_LATE` row now stop at a `#define` inside a body, so the row keeps its error and the accepted case stays accepted.
8. **`at_macro_type` has no `_scopes` test** (deviation): C expands a function-like macro whatever a Cove local is named, and plan 2 reports a local the macro replaces, so asking the oracle is exact without it.
9. **A value question writes a name bound to a C declaration of the C file as itself** (beyond the plan's "a name with no binding"): it means the same in the question as in the generated C; a C local, which the question lacks, gets a stand-in.
10. **`CReader` holds the `HeaderReader` through a nested `State`**, as `HeaderReader` stays in the anonymous namespace; `read_c_headers` is `CReader::read`. `generate_c` saves the answers on every return through a `done` lambda.
11. **`find_member` warns for `.`, `?.` and method calls in one place** (the plan named `member_type`, `member_call_type` and `chain_type`): all three meet the unknown object there; `coalesce_type` warns for `??`. The warning is placed at the member or the `??`.
12. **Tests the plan named differently**: the conditionals rows are in tests/run/conditionals and tests/diagnostics/conditionals; the complex `cabs` row is in tests/run/macro_calls; `impl double _Complex` is in tests/diagnostics/builtin_impls, as an impl error stops before type checking and could not share bit_precise_complex's file; dropped_arguments passes `--cflag -DNDEBUG`, since a single file has no `--release`.
13. **Tests whose expectations changed, each for its reason**: test_c_probe.sh counts one more compiler run (the `-E`) and the `#if 0` now drops its call; test_check.sh allows the two new caches; test_incremental.sh's missing-compiler case uses a wrapper that preprocesses and compiles nothing, as the fixture's `#ifndef GREETING` now needs the compiler before any compile; test_settings.sh expects the new message for a missing compiler; test_watch.sh accepts any status for `--cflag --watch`, which the `-E` run now passes to the compiler; builtin_impls' impl message names `_BitInt` and `_Complex`.
14. **Size** (overrun, pending the user's decision): `src/` grows by 901 code lines net (1,188 added, 287 removed, by `## Verification`'s formula against 083a395, after items 15 and 16) against the budget of 505, and 1,393 in all against about 790. By commit: bit-precise and complex types +81, conditionals and dropped arguments +328 (estimate about 120: the kept cache with its file list, the line-marker and error parsing, the `-M` filter, the shared cache reader), macro calls +479 (estimate about 300: the question parse with its preamble, the answers cache with its tag encoding, the stand-ins with Cove tag definitions). The `C_PRELUDE` move counts 37 lines each way. Every line serves the plan's design or a deviation above.
15. **Audit round 1 fixes**, each with the rule it changes and who reads it:
    - `tokens_text` keeps one space only where the source has whitespace or a comment between two tokens, as C's `#` does (C23 6.10.4.2); it joined every token with a space, so a dropped `NAME(f(x))` printed as `NAME(f ( x ))` and stringized `"f ( x )"`. Invariant: the text of a dropped argument, of a macro call's question and of a macro type is the call as C reads it. Readers: `parse_dropped_argument`'s argument text (printed by `expr_text`), `macro_call_text` (questions and `TypeKind::Macro` printing), the unknown-argument message. tests/run/conditionals prints `NAME(f(x))`, `NAME(slot.value)` and `NAME(a  +  b)`.
    - A name a macro call statement declares goes through `reject_capture`, as every block-scope declaration does (spec 7.12): it is a local of its block. tests/errors/macro_call_capture.
    - The untyped-call warning says what follows the decision instead of always "printed as written": `.` and a method call print as written, while `?.` and `??` take the call for a pointer (`note_null_tests` gives an unknown `?.` operand one level, `coalesce_type` tests an unknown `??` operand as one), which the C compiler then checks. Readers: the four warning sites, spec 2.4, macro-calls.md. tests/diagnostics/macro_calls covers `?.`, `??`, a method call and an argument of unknown type.
    - Not changed: the size budget, item 14, which is the user's to decide.
16. **After the audit's cap** (the final round, round 3, found these in the tree round 1 reviewed; the fixes are unreviewed, my choice pending the user's review, since each is a small exact fix of output that was wrong or silent):
    - The conditionals cache took clang's `<built-in>` and `<command line>` line markers, flag 1, for included files; `files_digest` of an unreadable file is "", so the cache never noticed a header's edit with clang, and the generated C kept a branch the build now drops. Pseudo-files are not listed, and an empty digest is a miss. Invariant: every answer in `cove-c-kept.cache` is checked against the content of every real file its run read. tests/project/test_unseen_c.sh flips a header's `#define` with `cc` and with clang, and failed before the fix.
    - A macro type's name now counts as a use for unused imports and gets an index record, as a named type's does (`unused_imports.cpp`, `index.cpp`), so an import used only through `VEC(int) *p` is no longer reported unused. tests/diagnostics/unused_imports (`vecs`), test_unseen_c.sh's index row.
    - A header's qualified `_BitInt(N)` (`const _BitInt(24)`) is read from its unqualified spelling, as `convert` adds the qualifiers. tests/diagnostics/bit_precise_complex's `bits_limit`.
    - A value question whose answer is a type Cove does not model (`_Float16`) is an untyped call with the reason "C gives it a type that Cove does not model", so `.` on it warns instead of saying nothing. tests/diagnostics/macro_calls' `HALF(1).v`.
    - The error for a macro call that names no type where only a type may come gives libclang's reason, or for a call that declares, that Cove reads its declarations only in a function body; it gave the declarations reason for every call, also a parenthesized one. tests/errors/file_scope_macro_call now expects libclang's reason for `DECLARE_FN(one)`, a function definition, which the statement probe cannot declare at block scope either.
    - A statement that declares prints its call as the question read it: its arguments are `dropped`, so a Cove name among them is not lowered (`DECLARE_COUNTER(hits)` beside a Cove `int hits` printed `DECLARE_COUNTER(main__hits)`). The statement test also checks that the callee is a name. tests/run/macro_calls' `hits` and `global_hits`.
    - Comments and ARCHITECTURE.md say how `tokens_text` spaces tokens (a fix-round-1 staleness).
    - Not fixed, recorded in macro-calls.md: a name a macro call statement declares whose declaration libclang finds invalid has the unknown type with no warning at its uses. The final round's advisories are not taken: among them, a `ProbeCache` class that became free functions (`read_cache`, `write_cache`, `command_key`), `kept_probe` building the probe's C itself rather than through `c_file_prefix` and `directives_source` with markers (it keeps in-body `#include`s, whose macros reach the lines after them, as C's preprocessor does), and the redundant null test at resolve.cpp's `c_head` that the analyzer flagged once `find_hoisted_directives` changed.
17. **Post-cap review fixes (2026-12-01)**, after rebasing onto the fix-ups of checked-names-and-calls (the user's ruling that an `#include` inside a body is an error) and module-c-visibility:
    - Dead code of an `#include` in a body: `kept_probe` writes its lines through `headers_source` and `directive_chunks`, as libclang's C file does; it built them itself only to keep such an include, which libclang left out. The rebase dropped libclang's skipped runs (`Module::is_skipped`, `Context::skipped`) and the scoped-include texts this phase had adapted.
    - Phase 1's report of a misplaced `#include` follows the compiler's `#if` decisions: `report_misplaced_includes` (`parser.cpp`) decides from the kept tokens, at the end of `decide_conditionals` and so before the headers are read, in one place for a parsed and a cached C file; a skipped branch's braces no longer count. tests/diagnostics/misplaced_include's `opened`. This closes phase 1's gap of libclang deciding that `#if` (checked-names.md, docs/rationale.md).
    - module-c-visibility's `pick` row took its untyped call from `own_id(q)`, an identity macro this phase types; it uses `own_ref(q)`, which pastes its argument, so the member reports on an unknown type stay pinned.
    - Finding 1: a declaring macro statement drops only the argument that spells a declared name (`MacroAnswer::Declared::at`, libclang's file location of the name in the call, cached; `macro_argument_ends`); the others are resolved, checked and lowered. tests/run/macro_calls' `DECLARE_INIT(begun, start() + hits)`, tests/diagnostics/macro_calls' `strat()`, test_unseen_c.sh's cache row.
    - Finding 2: unused imports mark the C tags of a macro call's type, a macro type and a macro statement's declarations (`macro_tags`). tests/diagnostics/unused_imports' points, marks and cells. A value's tag that only an argument gave is marked too, recorded in unused-imports.md until plan B.
    - Finding 3: the `-E` run leaves out `-P`, and a run whose output does not name each probe file cannot tell, an error, not cached; preprocessor.md's gap of a compiler without line markers is closed. test_unseen_c.sh's `-P` and `nomarks` rows.
    - Finding 4: a macro call's question reads the call at file scope too (`declares_at_file_scope`), so `DECLARE_FN(one)` where only a type may come gets the header advice, not libclang's error about Cove's typedef. tests/errors/file_scope_macro_call, spec 2.4.
    - Finding 6: tests/diagnostics/bit_precise_complex reads `bits_limit.x`, which shows `const _BitInt(24)`.
    - Finding 5 is plan G's, not changed here.
    - The fix-up review's findings: the file-scope reading is a question of its own, the call alone, asked only where only a type may come (`TypeOracle::macro_declares_at_file_scope`), and ignores a declaration libclang makes up on a line with an error, so `HELP(1)` where only a type may come gets libclang's reason again (tests/errors/file_scope_macro_value); unused-imports.md records that a function, variable or typedef an expansion names marks no import (plan B's exact unused imports, which records what an expansion references, would replace `macro_tags`); ARCHITECTURE.md lost the skipped runs libclang gave; the rationale explains the statement's value arguments. Not taken: calling `report_misplaced_includes` from `generate_c` rather than at the end of `decide_conditionals`, because that line of `generate_c` is changed by the macro-calls commit, so the fix-up would not autosquash into the conditionals commit; one walk for `macro_call_text` and `macro_argument_ends`; resolving a statement's value arguments after its declared names (`DECLARE_INIT(n, sizeof n)`); the argument index across a top-level `,` inside braces; a run whose line markers enter no file, which GCC's markers always flag.
