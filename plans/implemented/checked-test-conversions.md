---
depends-on: [checked-names-and-calls, trustworthy-test-results]
---

# Checked Test Conversions — Implementation Plan

## Overview

Today `test::equal<int>(n, 0)` passes for a `size_t n` of 4294967296. C converts the argument to `int` before the compare, and only a `-Wconversion` pragma around a test file's generated C stops it. The pragma misses `bool`, signedness, generic and `inline` copies, and helper modules. This plan moves the rule into Cove's type checker:

- A new Cove attribute, **`[[exact]]`**, marks a parameter whose argument must already have the parameter's type. An argument that would convert is a Cove error at the argument.
- `std::test` marks the compared values of `equal`, `equal_text` and `equal_c_text`.
- The pragmas in [src/backend/emit_c.cpp:874-913](../src/backend/emit_c.cpp#L874) go.
- A *constant* argument is judged by its value, not its type: it passes when the parameter's type holds that value exactly. A constant is an integer constant expression whose value the checker knows: a literal, an enumerator, a `constexpr` object, an object-like macro, or arithmetic over those. So `equal<size_t>(v.len(), 5)` and `equal<uint8_t>(b, UINT8_MAX)` compile, and `equal<uint8_t>(b, 300)` and `equal<uint8_t>(b, UINT8_MAX + 1)` do not.

The rule runs where every argument already meets its parameter, `Checker::check_argument_conversions` ([src/sema/check_expr.cpp:209](../src/sema/check_expr.cpp#L209)). The checker lacks some of the information the rule needs, and this plan supplies it:

- **Values of constants.** One evaluator in the checker (`Checker::constant_value`, new) computes them. It replaces the literal-only reader of index designators (`index_value`, [src/sema/check_compose.cpp:120](../src/sema/check_compose.cpp#L120)) and the vector lane index's `strtoull` ([src/sema/check_expr.cpp:770](../src/sema/check_expr.cpp#L770)). The header reader gives each object-like macro and C enumeration constant its value through libclang, and keeps it in the header cache.
- **Enumerators.** Their values follow C23's implicit rule, and their type follows C23 6.7.2.2: the enum's type when it has a fixed underlying type or when a value does not fit `int`.
- **Types the checker gets wrong today.** `sizeof`, `alignof` and a pointer difference have an unknown type. An integer literal's type ignores its value, so `4294967296` is an `int`.
- **String literals.** A literal becomes `Str` only after today's argument check runs.

The change touches the parser, the header reader (`c_headers.cpp`), collection, the checker (`check_expr.cpp`, `check_impl.cpp`, `check.cpp`, `check_compose.cpp`, `types.cpp`, and the new `check_constant.cpp` and `check_exact.cpp`), the backend (the pragmas go), `lib/std/test.cove`, spec 7.1, 7.8, 3.3 and a new section 7.13, and the documents Documentation Impact lists. Line numbers are those of main at 6e8387e. [checked-names-and-calls](checked-names-and-calls.md), [cove-assert-text](cove-assert-text.md) and [trustworthy-test-results](trustworthy-test-results.md) land first and move some of them.

**Size budget (hard).** `src/`: at most **270 code lines** of net growth (no blank lines or comments), about 450 in all with the doc comments and blank lines the conventions add. `lib/std/`: at most **2 code lines**. Tests and documents are not counted. The estimate is 240, after 75 lines the new design removes.[^budget]

---

## Decisions Made by the User

1. `std::test`'s checks must not silently convert their arguments, so that comparing an `int` with a `uint8_t`, or a value that changes on conversion, cannot pass by accident (2026-11-30). The rule moves from the C compiler's warning pragmas into Cove's own type checker, as a Cove error at the argument, for every case, and the pragmas are dropped.
2. The accuracy series (2026-11-30): accurate information; missing information is a design problem, solved by restructuring; simple, holistic code. The user answers no questions in this series, so every open point below is decided by those rules.
3. The ruling on `trustworthy-test-results` (2026-11-30): the conversion rule moves into the checker in this follow-up plan, which also retires that plan's `#include` step.

Every other choice below is this plan's and may be changed.

---

## Architecture Decisions

### A general attribute, `[[exact]]`, on the parameters that compare values

A parameter declared `[[exact]] T got` takes no implicit conversion: its argument must already have type `T`, or be a constant that `T` holds. Cove consumes the attribute, and the generated C is the same as without it.

`std::test` marks both parameters of `equal`, `equal_text` and `equal_c_text`. It leaves `ok` unmarked in `check`, `require` and `checkf`, since a condition converts to `bool` by C's truth test, as `if` does.[^why-attribute]

The precedents:

- `[[discardable]]` is a Cove attribute that the checker reads from the called function's declarations (`is_discardable`, [src/sema/check.cpp:351](../src/sema/check.cpp#L351)).
- Every argument already passes through `check_argument_conversions`, which applies spec 8.4's and 7.11's conversion rules (`check_type_parameter_conversion`, [src/sema/check_expr.cpp:185](../src/sema/check_expr.cpp#L185)).
- A literal's conversion to `Str` already looks through parentheses and `?:` branches (`convert_literal_to_str`, [src/sema/check_expr.cpp:723](../src/sema/check_expr.cpp#L723), spec 7.7).

### What "converts" means

C23 converts an argument as if by assignment to the parameter's unqualified type (6.5.2.2, 6.5.16.1). For an `[[exact]]` parameter, the checker first looks through the argument:

- parentheses are skipped;
- each branch of a `?:` is checked on its own, since the result is one of the branches' values.

Each expression left after that is a *leaf*. A leaf is exact when one of these holds:

1. **A constant of the parameter's own kind.** A character constant of one character or one escape sequence, such as `'a'` or `'\xC3'`, for a `char` parameter: its value is a `char`'s converted to `int` (C23 6.4.4.5), so it converts back unchanged. `nullptr` for a pointer parameter. An enumeration constant of the parameter's enum type.
2. **A constant the parameter's type holds exactly.** The parameter must be an arithmetic built-in type (an integer, `bool`, `char` or real floating type; not an enum). The leaf must be one of:
    - an integer constant expression with a value Cove knows (next section);
    - a floating literal, under unary `+` and `-`, for a floating parameter.

    "Exactly" means on every 64-bit target. `char` holds only 0 to 127, since its sign differs by target, and `long double` holds what `double` holds.
3. **Same type.** The leaf's type after lvalue conversion (top-level qualifiers dropped, an array or function decayed to a pointer) is the parameter's type without top-level qualifiers, by `same_type`. Typedefs are seen through, so `size_t` and `unsigned long` are one type. An enum is its own type, not its underlying type.
4. **Object pointer to `void *`.** The leaf is a pointer to an object type and the parameter a pointer to `void`. C keeps the address (6.3.2.3), so `equal<const void *>(p, q)` compares the pointers as they are.

Anything else converts and is an error. Three cases have messages of their own:

- a leaf or parameter that is a type parameter gets spec 8.4's error (`check_type_parameter_conversion`);
- an integer constant whose value or type Cove cannot tell, as defined in the next section, gets a "cannot tell" error;
- a leaf or parameter whose type Cove cannot see gets a "cannot tell" error too.

The worked table uses `int i; long l; unsigned u; uint8_t b; size_t n; bool f; char c; float x; double d; int *p; char *s; Str t; enum Color k;`, and these definitions:

- `enum Small : unsigned char { ONE = 1 }`;
- `enum Big { SMALL = 1, HUGE = 3000000000 }`;
- `constexpr int LIMIT = 300;`;
- `#define SIXTEEN (1 << 4)`.

| Call | Result | Why |
|---|---|---|
| `equal<int>(i, 5)`, `equal<size_t>(n, 5)` | passes | same type; 5 fits |
| `equal<size_t>(n, sizeof(int))`, `equal<ptrdiff_t>(p - p, 0)` | passes | `sizeof` is a `size_t`, a pointer difference a `ptrdiff_t` |
| `equal<int>(n, 5)` | error | `unsigned long` converts to `int` |
| `equal<long>(l, i)` | error | `int` converts to `long`, whether or not the value is kept |
| `equal<uint8_t>(b, b + 1)` | error | `b + 1` is an `int` (integer promotion) and no constant |
| `equal<uint8_t>(b, 255)` / `(b, 256)` | passes / error | the constant fits / does not |
| `equal<uint8_t>(b, UINT8_MAX)` / `(b, UINT8_MAX + 1)` | passes / error | the macro's value is 255; 256 does not fit |
| `equal<uint8_t>(b, SIXTEEN)`, `equal<uint8_t>(b, ONE)` | passes | 16 and 1 fit, whatever their types |
| `equal<uint8_t>(b, LIMIT)` | error | the `constexpr` object's value 300 does not fit |
| `equal<int>(i, HUGE)` / `equal<long>(l, HUGE)` | error / passes | 3000000000 fits `long`, not `int` |
| `equal<int>(i, SMALL)` | passes | 1 fits `int`, though `SMALL` has type `enum Big` |
| `equal<unsigned>(u, -1)` | error | `unsigned` does not hold -1 |
| `equal<int>(i, -1u)` | error | `-1u` is 4294967295 |
| `equal<long>(l, 4294967296)`, `equal<long>(l, 2 * 4294967296)` | passes | both fit; the literal is a `long` |
| `equal<int>(i, INT_MAX + 1)` | error | cannot tell: signed overflow has no value in C |
| `equal<bool>(f, 1)` / `(f, 2)` | passes / error | `bool` holds 0 and 1 |
| `equal<bool>(f, i != 0)` | error | a comparison of a variable is an `int`; write `check(i != 0)` |
| `equal<char>(c, 'a')`, `equal<char>(c, 65)`, `equal<uint8_t>(b, 'A')` | passes | a character constant fits `char`; 65 is in 0 to 127; `'A'` is 65 |
| `equal<char>(c, 200)` | error | `char` holds 200 only where it is unsigned |
| `equal<double>(d, 2)`, `equal<float>(x, 0.5)` | passes | both values are exact |
| `equal<float>(x, 0.1)`, `equal<float>(x, 16777217)` | error | neither is exact in a `float`; write `0.1f` |
| `equal<double>(d, x)`, `equal<int>(i, 3.0)` | error | `float` converts to `double`; a floating literal fits floating types only |
| `equal<int>(i, k)` | error | the variable's type, `enum Color`, converts to `int` |
| `equal<const void *>(p, s)`, `equal<const void *>(p, nullptr)` | passes | object pointers keep their address; `nullptr` is a pointer constant |
| `equal_c_text(s, "abc")`, `equal_text(t, "abc")` | passes | `char *` is `const char *` but for qualifiers; the literal is a `Str` (7.7) |
| `equal<int>(i, f ? 1 : 2)`, `equal<uint8_t>(b, f ? b : 0)` | passes | each branch is exact |
| `equal<int>(i, offsetof(S, x))` | error | cannot tell: a function-like macro's result has no type Cove sees |
| `equal<T>(a, 5)` in a generic body | error | spec 8.4: a type parameter converts only to itself |
| `check(i == 1)`, `check(p)` | passes | `ok` is not `[[exact]]` |

### The values of integer constants: one evaluator

`Checker::constant_value(const Expr *)` gives an integer constant expression's value and C type, as C23 6.6 defines them, when the checker can know them exactly. Its result is one of three states:

- **Known:** a value and its type;
- **None:** the expression is no constant Cove evaluates; the exact rule then judges it by its type;
- **Unsure:** the expression is a constant, but C does not define its value, or its type depends on values Cove does not know; the exact rule says it cannot tell.

| Expression | Value |
|---|---|
| integer literal | its digits; its type by C23 6.4.4.1 (next section) |
| `true`, `false` | 1, 0, `bool` |
| character constant `'c'` without a prefix | the byte when it is 0 to 127 (one character, or the escapes `\n \t \r \0 \a \b \f \v \\ \' \" \?`, `\x…` and octal); any other is None, as its value depends on `char`'s sign |
| a Cove enumerator | its value, below; Unsure when its value or its enum's type is not known |
| a Cove `constexpr` object of integer type, at file or block scope | its initializer's value, which C23 requires to fit its type; None for a brace list |
| a C name with a value (`CName::constant`) | that value, with the name's type: an object-like macro of a header or of the module's own `#define`s, or an enumeration constant of a header |
| `( e )` | `e`'s |
| `+e`, `-e`, `~e`, `!e` | on the promoted type; an unsigned result wraps; a signed result out of range is Unsure |
| `a op b`, op one of `* / % + - << >> & ^ \|` | both converted to the usual arithmetic type (`common_arithmetic`), `promoted` of `a` for shifts; unsigned results wrap; signed overflow, division by zero, a negative shift count, or one not below the width, a left shift of a negative value, and a right shift of a negative value are Unsure |
| `a op b`, op one of `== != < > <= >= && \|\|` | 0 or 1, `int` |
| `(T)e`, `T` an integer type | `e` converted: wraps for unsigned `T`, `!= 0` for `bool`, Unsure when a signed `T` does not hold it |
| anything else (`sizeof`, a variable, a call, `?:`, a floating operand, a command-line macro) | None |

An operand that is Unsure makes the whole expression Unsure, and one that is None makes it None. The arithmetic is done in `__int128`, which holds every value of every 64-bit type exactly. A result of a 128-bit type that does not fit is Unsure.

**Enumerators.** `Checker::enum_values(const TagDecl &)` computes an enum's values once, in order, and keeps them in a map:

- an enumerator with `= e` takes `e`'s value;
- the first one without takes 0, and each later one without takes the previous value plus 1;
- `e` may name an enumerator of the same enum that comes before it, which the partly built map answers. One that comes after it is None.

An enum's constants have type C23 6.7.2.2 gives them, which `Checker::enumerator_type` computes:

- the enum's type when it has a fixed underlying type;
- else `int` when every value is known and fits `int`;
- else the enum's type when some known value does not fit `int`.

When some value of an enum without a fixed type is not known, its constants keep `int` as their type in other messages, but are Unsure for the exact rule. The checker cannot tell whether their type is `int`.

**C names.** The header reader already parses one probe per object-like macro, `static __auto_type __cove_macro_NAME = (NAME);`, to type it (`HeaderReader::type_macros`, [src/sema/c_headers.cpp:362](../src/sema/c_headers.cpp#L362)). The module's own `#define`s go through the same parse once `checked-names-and-calls` reads them. For each valid probe of integer type, `clang_Cursor_Evaluate` on the probe's `VarDecl` gives the initializer's value: `CXEval_Int`, signed or unsigned by `clang_EvalResult_isUnsignedInt`. A header's enumeration constant gets `clang_getEnumConstantDeclValue`, or `clang_getEnumConstantDeclUnsignedValue` for an unsigned type. Both are kept in `CName::constant`, and the header cache writes each one on its name's line. A probe of a 128-bit type gets no value, since libclang's results have 64 bits.[^libclang-values]

The same evaluator serves the two places that read constants today:

- **Index designators.** `record_index` takes the value from `constant_value`, so `[LAST] = 1` with a macro `LAST` is checked by spec 5.5's mixing rule like `[3] = 1`. `index_value`, a second literal reader, goes.
- **Vector lanes.** A lane index past the last lane is reported when `constant_value` knows it, so `v[LANES]` is checked like `v[4]`.[^one-evaluator]

### Other types the checker learns

Each is a restructuring the rule needs to give an accurate answer. Each also corrects what other messages and the editor index show.

- **`sizeof`, `alignof` and a pointer difference** get `unsigned long` and `long`. These are the LP64 `size_t` and `ptrdiff_t` of every target Cove has (`lane_size` already assumes LP64, [src/sema/types.cpp:194](../src/sema/types.cpp#L194)). `sizeof_type` keeps an unknown type for a call argument that is a type (`ExprKind::TypeArg`).[^lp64]
- **An integer literal** gets the first type of C23 6.4.4.1's list, for its suffix and base, that holds its value. So `4294967296` is a `long` and `0xFFFFFFFF` an `unsigned int`. A decimal literal above `LONG_MAX` without `u` has no standard type, and stays unknown.
- **A string literal argument** converts to `Str` inside `check_argument_conversions`, before the exact rule sees it. Today the conversion runs in a later pass, `convert_literal_arguments`, which this plan removes. That pass compared a bound method call's arguments with the wrong parameters, one place off. So a literal passed to a bound method's `Str` parameter now converts too.

### The messages

Each error is at the leaf. `<n>` is the argument's position as written, and `<f>` the called function's name.

| Case | Message |
|---|---|
| converts | `argument <n> of '<f>' has type '<A>', and its [[exact]] parameter of type '<P>' takes no conversion (spec 7.13)` |
| a constant does not fit | `argument <n> of '<f>' is the constant <v>, which its [[exact]] parameter of type '<P>' does not hold exactly on every 64-bit target (spec 7.13)` |
| cannot tell | `cannot tell whether argument <n> of '<f>' converts to its [[exact]] parameter, since Cove does not know <what>; cast the argument to the type it should have (spec 7.13)` |

- `<A>` and `<P>` are `describe_type` of the leaf's type after lvalue conversion and of the parameter's type, as other checker messages print them (`size_t` prints `unsigned long`).
- `<v>` is the constant's value in decimal, or a floating literal's text.
- `<what>` is `the argument's type`, `the parameter's type`, or `the argument's value, which C leaves undefined or which depends on values Cove does not evaluate`.[^cannot-tell]

### Which calls are checked

`[[exact]]` is read from the called function's declarations, its first one and its definition, as `[[discardable]]` is. Every call the checker resolves to a function checks it:

- a direct call;
- a call of a generic's copy, with the parameter types after substitution;
- a method call, `T::f(…)` and `Tr::m(p, …)`;
- a call through a bound (spec 8.7), which reads the trait's declaration.

A trait function and each impl of it mark the same parameters, as they agree on `const` (spec 3.3). A call through a function pointer is not checked, since a pointer's type carries no attribute, just as C's `[[nodiscard]]` is not part of a type.[^pointer-calls]

The rule applies in every build and every module, not only to test files. A generic body is checked once with its type parameters opaque (spec 8.4). So every copy, `inline` copy and helper module is covered with no extra work.

### Where `[[exact]]` may be written

`[[exact]]` may be written only before a parameter's type, as in `[[exact]] int v`, on a function declared at file scope, in an impl or in a trait. Everywhere else it is an error:

- `Parser::parse_attribute` rejects it everywhere else the parser sees attributes, with `'[[exact]]' goes before a parameter's type, as in 'bool same([[exact]] int a, [[exact]] int b)' (spec 7.13)`;
- `Checker::check_derived_exprs` rejects it on the parameters of a function pointer, a typedef of a function type, a type name, or a block-scope function declaration, whose calls the rule cannot see, with `'[[exact]]' marks a parameter of a function declared at file scope, in an impl or in a trait; a function pointer, a typedef or a block-scope declaration takes none (spec 7.13)`.

The precedents for a placement error are `[[vector]]`'s in `parse_attribute` ([src/parse/parser.cpp:553](../src/parse/parser.cpp#L553)) and `[[inline]]`'s in `Checker::inline_statement`.

### Test code keeps C's conversions

The pragmas made every narrowing conversion in a test file's own code an error, `int x = n;` included. With the rule in the checker, only the arguments of `[[exact]]` parameters are checked, and a test file compiles as any other module does. `trustworthy-test-results` added an `#include` step to keep headers out of the pragmas, and that step goes with them.

---

## Dependency Note for `checked-names-and-calls`

`checked-names-and-calls` needs no change for this plan. This plan builds on two of its pieces, and its implementer should keep them as that plan describes:

- **Own `#define`s in the shared probe parse.** A module's own `#define`s must go through the same `type_macros` probe parse as a header's macros, as its "A module's C file includes its own preprocessor lines" says. That way each probe `VarDecl` exists in `probes_unit` until `type_macros` disposes of it, and this plan evaluates it there. If its implementation types the own `#define`s in another parse, that parse must evaluate its probes the same way.
- **Cache line layout.** Its new cache fields (`function_like`, `names_type`, `directive`) go after `noreturn` on `typedef`, `value` and `macro` lines. This plan adds one `constant` field after those and before the name.

---

## Public API

`lib/std/test.cove`, the three checks (doc comments say that the arguments take no conversion, spec 7.13):

```cove
[[discardable]] Outcome equal<T: ops::Eq + Show>([[exact]] T got, [[exact]] T expected);
[[discardable]] Outcome equal_text([[exact]] Str got, [[exact]] Str expected);
[[discardable]] Outcome equal_c_text([[exact]] const char *got, [[exact]] const char *expected);
```

Compiler, `src/sema/types.h`:

```cpp
/** An integer constant's value: every value of a 64-bit C type, exactly (spec 7.13). */
__extension__ typedef __int128 WideInt;

/**
 * True if builtin `kind` holds `value` exactly on every 64-bit target (spec 7.13): an integer type by its LP64 range,
 * `char` as 0 to 127, `bool` as 0 and 1, a real floating type when the value's significant bits fit its significand
 * (24 bits for float, 53 for double and long double).
 */
bool holds_integer(BuiltinKind kind, WideInt value);

/** The value of an integer literal's text, its suffix ignored, or nullopt if it does not fit 64 bits or is no integer. */
std::optional<uint64_t> integer_literal_value(const std::string &text);
```

`src/sema/c_headers.h`, in `CName`:

```cpp
/** An object-like macro's or enumeration constant's integer value, as libclang evaluates it (spec 7.13). */
std::optional<WideInt> constant;
```

`src/sema/check_internal.h`:

```cpp
/** An integer constant expression's value as the checker knows it (spec 7.13). */
struct ConstantValue {
    enum class State : uint8_t { None, Known, Unsure };
    State state = State::None;
    WideInt value = 0;                // Known
    const SemType *type = nullptr;    // Known: its C type, an integer builtin or an enum
};

/** The declarations of a called function that may mark its parameters [[exact]]: its first one and its definition. */
using ExactDeclarations = std::array<const Decl *, 2>;

/** `function`'s decl and definition, or two nulls for a call whose callee is no Cove function (spec 7.13). */
ExactDeclarations declarations_of(const Symbol *function);

/** Whether parameter `index` (a method's `self` is 0) is [[exact]] in either declaration (spec 7.13). */
bool exact_parameter(const ExactDeclarations &declarations, size_t index);

// Checker, changed and new private members:
void check_argument_conversions(const SemType *function, const std::vector<Expr *> &args, size_t skipped,
                                const ExactDeclarations &declarations);
void check_derived_exprs(Type *type, bool declares_function = false);
void check_exact_argument(const Expr *arg, const SemType *param, size_t position, const std::string &callee);
ConstantValue constant_value(const Expr *expr);
ConstantValue enumerator_value(const Enumerator &enumerator);
const SemType *enumerator_type(const Enumerator &enumerator);
const std::vector<ConstantValue> &enum_values(const TagDecl &tag);
std::unordered_map<const TagDecl *, std::vector<ConstantValue>> _enum_values;   // filled in order, by enum_values
std::unordered_set<const Decl *> _constants_in_progress;                        // constexpr objects being evaluated
```

---

## Internal Structure

**`check_exact_argument`**, in order:

```cpp
const Expr *leaf = strip_parens(arg);

if (leaf->kind == ExprKind::Conditional) {        // each branch on its own
    check_exact_argument(leaf->lhs, param, position, callee);
    check_exact_argument(leaf->rhs, param, position, callee);
    return;
}

const SemType *to = _types.without_quals(param);
const SemType *from = _types.without_quals(_types.decayed(leaf->sem));
// 1. either is a type parameter: check_type_parameter_conversion(param, leaf->sem, leaf->loc); return
// 2. own kind (rule 1): a nullptr literal and a pointer `to`; a one-character constant and `char`; an enumerator whose
//    owner lowers to `to`: return
// 3. `to` an integer or real floating builtin (rule 2):
//    a floating literal, under unary + and -: the floating rule; return, with the constant message if it fails
//    else constant_value(leaf): Known -> holds_integer(to->builtin, value), else the constant message; return
//                               Unsure -> the cannot-tell message (its value); return
//                               None -> go on
// 4. either type unknown: the cannot-tell message (the argument's or the parameter's type); return
// 5. same_type(from, to), or `from` a pointer to a non-function and `to` a pointer to void: return
// 6. the converts message
```

The floating rule: a `float` literal fits every real floating type; a `double` literal fits `double` and `long double`, and fits `float` when `static_cast<double>(static_cast<float>(real)) == real`; a `long double` literal fits only `long double`. `real` is `std::strtod` of the text without its `f`, `F`, `l` or `L` suffix, negated for a unary `-`. A decimal-float suffix has no value.

A one-character constant: the text starts with `'`, and between the quotes holds one byte that is not `\`, or one escape sequence (`\` and one character, `\x` and hex digits, or one to three octal digits). Two bytes or more of UTF-8 make several characters.

**`constant_value`** dispatches on the expression kind with `if`s, one helper per row of the evaluator table: `literal_constant`, `named_constant`, `unary_constant`, `binary_constant`, `cast_constant`. A file-local `fit(WideInt, const SemType *)` converts a value to a type: an unsigned type wraps it modulo 2 to the type's width; a signed type keeps it when `holds_integer` does and gives Unsure otherwise; `bool` gives `value != 0`. For an enum, `fit` uses its fixed underlying type. An enum without one is treated as `int` when `enumerator_type` gives `int`, and gives Unsure otherwise. The widths come from `lane_size` (LP64), with `bool` 1 and the 128-bit types 128.

**`named_constant(const NamePath &)`**:

- an enumerator (`path.sym->enumerator`, `path.local.enumerator`): `enumerator_value`;
- a `constexpr` object (`path.sym` a variable, or `path.local.decl`, whose group has `STORAGE_CONSTEXPR` and an initializer that is no brace list): `constant_value` of the initializer, then `fit` to `decl_type`. The object goes into `_constants_in_progress` while its initializer is evaluated, so a cycle gives None.
- a C name with `c_decl->constant`: Known, with `c_decl->type`;
- anything else: None.

**`enum_values(tag)`** builds the enum's vector in `_enum_values[&tag]` one enumerator at a time, so a reference to an earlier enumerator finds its value already there. **`enumerator_value(e)`** is the entry at `e`'s index in `e.owner->enumerators`: None when `e` comes after the enumerator being built, else the entry with `enumerator_type` as its type.

---

## Ordered Implementation Steps

Work in a worktree on `feature/checked-test-conversions`, from the tip of the last of the plans it depends on. Build with `make` after each compiler step. Bracketed numbers are each step's estimated share of the budget, in code lines. `-Werror=switch-enum` and `-Werror=missing-prototypes` apply: test expression kinds with `if`, and keep file-local helpers in an anonymous namespace.

1. **`src/parse/ast.cpp`, `src/parse/ast.h`** [2]:
    - `is_cove_attribute` (ast.cpp:37) accepts `exact`, so `attributes_text` never prints it and trustworthy's unknown-attribute error does not fire.
    - `Enumerator` (ast.h:291) gets `const TagDecl *owner = nullptr;`, "Parser: the enum that declares it".
    - Check: `grep -n '"exact"' src/parse/ast.cpp` shows one match.

2. **`src/parse/parse_decl.cpp`, `src/parse/parser.cpp`, `src/parse/parser_internal.h`** [5]:
    - `parse_enum_body` (parse_decl.cpp:1053) sets `enumerator.owner = tag;`.
    - `parse_attributes` and `parse_attribute` take `bool on_parameter = false` (parser_internal.h:126-127), and `parse_attributes` passes it on.
    - `parse_decl_specifiers` (parse_decl.cpp:709-710) passes `ctx == DeclContext::Param`.
    - `parse_attribute`, beside the `[[vector]]` error, calls `fatal` with the parser message of "Where `[[exact]]` may be written" for an attribute named `exact` without a prefix when `!on_parameter`.
    - Check: `tests/errors/exact_placement` (step 15) fails with the message.

3. **`src/sema/symbols.h`, `src/sema/collect.cpp`** [2]: add `Symbol::enumerator` (`const Enumerator *`, "EnumConstant: its enumerator"), set in `declare_enumerators` (collect.cpp:251) next to `enumerator.sym = sym;`.

4. **`src/sema/types.h`, `src/sema/types.cpp`** [30]: `WideInt`, `holds_integer` and `integer_literal_value` of Public API, beside `lane_size`.
    - `holds_integer` on a real floating `kind` is true when `value` is 0, or when its magnitude, with its trailing zero bits shifted out, has at most the significand's bits (`std::bit_width`, `std::countr_zero` on the 64-bit magnitude; a magnitude above 64 bits holds nothing).
    - On `char`, `holds_integer` is true for `0 <= value <= PORTABLE_CHAR_MAX`.
    - On another integer kind, its width and signedness (`is_unsigned_builtin`) decide: unsigned holds `0 … 2^width - 1`, signed holds `-2^(width-1) … 2^(width-1) - 1`. Any other kind holds nothing.
    - Named constants, each with a comment saying what it tracks:
        - `PORTABLE_CHAR_MAX = 127`: `CHAR_MAX` where `char` is signed, the smaller of the two targets' values;
        - `FLOAT_SIGNIFICAND_BITS = 24`: `FLT_MANT_DIG` of IEEE binary32;
        - `DOUBLE_SIGNIFICAND_BITS = 53`: `DBL_MANT_DIG`, and the least a 64-bit target's `long double` has (64 on x86-64, 113 on AArch64 Linux, 53 on Apple).
    - `integer_literal_value` takes over `index_value`'s body ([src/sema/check_compose.cpp:120-154](../src/sema/check_compose.cpp#L120)), reading a `std::string` and keeping its prefix and suffix handling.
    - Check: step 15's diagnostics give `b, 255` no error and `b, 256` the constant message.

5. **`src/sema/c_headers.h`, `src/sema/c_headers.cpp`** [29]:
    - `CName::constant` of Public API.
    - `HeaderReader::_macro_constants` beside `_macro_types` (line 146). In `type_macros` (line 383), for each probe whose `expansion_type` is an integer type or an enum, call `clang_Cursor_Evaluate(probe)` before `probes_unit` is disposed. When the result's kind is `CXEval_Int` and the type has at most 64 bits, store the value as `clang_EvalResult_getAsUnsigned` when `clang_EvalResult_isUnsignedInt`, else as `clang_EvalResult_getAsLongLong`. Call `clang_EvalResult_dispose` on every result.
    - `record` (line 299): a macro takes its `_macro_constants` entry. A `CXCursor_EnumConstantDecl` takes `clang_getEnumConstantDeclUnsignedValue` when its type is unsigned (`clang_getCanonicalType`, `CXType_UInt` to `CXType_ULongLong`), else `clang_getEnumConstantDeclValue`.
    - The cache: `write_entries` (line 1103) writes `-` or the value in decimal, after `checked-names-and-calls`' fields, and `read_entries` (line 946) reads it back. Both go through two file-local helpers, `constant_text(std::optional<WideInt>)` and `read_constant(std::istream &)`, since streams have no `__int128`.
    - The cache key already holds a digest of the cove executable, so a cache an older cove wrote is not read.
    - Check: `cove check --index` twice on a scratch file with `#define TOP 255` and `void f([[exact]] unsigned char v); … f(TOP);` gives no error both times; the second run reads `cove-c-headers.cache` (delete it to compare).

6. **`src/sema/check_constant.cpp`** (new) [125]: the license header and a file doc comment (spec 7.13's constants). It holds `constant_value`, `enumerator_value`, `enumerator_type` and `enum_values` as Checker members, and `fit`, `literal_constant`, `character_value`, `unary_constant`, `binary_constant` and `cast_constant` as Internal Structure gives them. Arithmetic uses `__builtin_add_overflow`, `__builtin_sub_overflow` and `__builtin_mul_overflow` on `WideInt`, so a 128-bit overflow is Unsure.

7. **`src/sema/check_expr.cpp`** [−5]:
    - `integer_literal_type` (line 319) keeps the `wb` case. It takes the value from `integer_literal_value` (unknown when there is none), and returns the first type of `int`, `unsigned int`, `long`, `unsigned long`, `long long`, `unsigned long long` that `holds_integer` accepts, unknown when none does. It skips:
        - a type of lower rank than the suffix's `l` or `ll`;
        - a signed type when the suffix has `u`;
        - an unsigned type for a decimal literal without `u` (C23 6.4.4.1).
    - `name_type` (line 263): the `EnumConstant` case and the `path.local.enumerator` case both return `enumerator_type` of the enumerator.
    - `sizeof_type` (line 255) returns `_types.builtin(BuiltinKind::UnsignedLong)` except for `ExprKind::TypeArg`, which stays unknown; update its doc comment (LP64 `size_t`).
    - `additive_type` (line 434): a pointer minus a pointer is `_types.builtin(BuiltinKind::Long)` (LP64 `ptrdiff_t`).
    - `index_type`'s lane check (lines 769-775): the lane is `constant_value(expr->rhs)` when Known and not negative; the message stays.
    - `check_argument_conversions` (line 209) takes `declarations`. For each argument, it first calls `convert_literal_to_str(args[i], params[i + skipped])`. Then it calls `check_exact_argument(args[i], params[i + skipped], i + 1, <name of the first non-null declaration>)` when `exact_parameter(declarations, i + skipped)`, else `check_type_parameter_conversion` as now. Update its doc comment.
    - `call_type` (line 680) passes `declarations_of(called_function(expr))`.
    - Delete `convert_literal_arguments` (lines 741-756) and its call in `check_expr` (line 82).
    - Check: `grep -rn 'convert_literal_arguments\|strtoull' src/sema/` prints nothing.

8. **`src/sema/check_compose.cpp`** [−30]:
    - Delete `index_value` (lines 115-154).
    - `record_index` (line 157) takes `std::optional<uint64_t> index`. Its caller (line 362) passes the Known, non-negative value of `constant_value(designator.index)`, and nullopt otherwise.

9. **`src/sema/check_impl.cpp`** [10]:
    - `member_call_type`'s method branch (line 361) passes `declarations_of(found.function)`.
    - `member_call_type`'s field branch (lines 366-368) calls `check_argument_conversions(member->sem, call->args, 0, {})` before it returns. This keeps a literal passed through a function pointer field converting to `Str` (`tests/run/str_literals`, `ops.measure("abcdef")`).
    - `bound_method_call_type` (line 506) passes `{found.declared, nullptr}`, and `trait_call_type` (line 568) passes `declarations_of(&function)`.
    - `check_trait_function` (line 272), after the `const_self` check, compares each parameter index of the longer list. When `exact_parameter({&declared, nullptr}, i) != exact_parameter({&defined, nullptr}, i)`, it reports `'<m>' does not match trait '<Tr>': its parameter '<name>' is [[exact]] in one and not in the other (spec 7.13)` at `defined.name.loc` and returns. A parameter without a name is given by its written position.

10. **`src/sema/check.cpp`** [20]:
    - `declarations_of` and `exact_parameter` go beside `is_discardable` (line 351). `exact_parameter` is true when a non-null declaration `is_function()` and its `type->params[index]` exists and has `find_attribute(param.attrs, "exact")`.
    - `check_group` (line 82) passes `declares_function = decl->is_function() && (group->storage & STORAGE_TYPEDEF) == 0 && _function == nullptr` to `check_derived_exprs`.
    - `check_derived_exprs` (line 103) treats its first layer as the declaration's own function only when `declares_function`. On every other `Function` layer, each parameter with an `exact` attribute gets the checker's placement message at the attribute's place. `check_type_exprs` keeps the default `false`.

11. **`src/sema/check_internal.h`** [14]: the declarations of Public API. Add `check_constant.cpp` and `check_exact.cpp` to the file list in the comment at the top, and remove `convert_literal_arguments`.

12. **`src/sema/check_exact.cpp`** (new) [50]: the license header, then `check_exact_argument` as Internal Structure gives it, with `fits_floating` and `one_character` in an anonymous namespace, and a file doc comment (spec 7.13's rule). The messages are those of "The messages".

13. **`src/backend/emit_c.cpp`** [−13]:
    - Delete `TEST_CODE_START` and `TEST_CODE_END` (lines 874-883), and their two writes in `emit_module_source` (lines 900, 912) with the comment on line 911.
    - Delete the `#include` branch and the helper `is_include_line` that `trustworthy-test-results` adds there.
    - Delete the `is_test_code` parameter and its `@param` line; the call (line 986) passes two arguments.
    - Check: `grep -rn 'diagnostic push\|is_test_code\|is_include_line' src/` prints nothing.

14. **`lib/std/test.cove`** [0]: put `[[exact]]` on both parameters of `equal`, `equal_text` and `equal_c_text`. Each doc comment adds "Its arguments take no conversion (spec 7.13)." Check: `grep -c '\[\[exact\]\]' lib/std/test.cove` prints 3.

15. **Tests.**
    - **New `tests/diagnostics/exact_parameters/`**, `main.cove` and `expected.txt`: the cases of Expected Behaviour. It uses functions of its own, with no `import std::test`:
        - `static bool same<T: ops::Eq>([[exact]] T got, [[exact]] T expected)` and `static void take_int([[exact]] int v)`;
        - a method, a trait with an impl and a bound call, and `Pick::pick(&p, l)`;
        - a vector parameter;
        - the placement cases the checker reports;
        - `import c "stdint.h";` and `import c "limits.h";` for `UINT8_MAX` and `INT_MAX`.

        Write `expected.txt` from the messages of "The messages"; its columns are where the checker places each leaf, which the first run shows.
    - **New `tests/errors/exact_placement/`**: `main.cove` holds `static void after(int v [[exact]]) { (void)v; }`, and `expect` the parser message.
    - **New `tests/run/exact_parameters/`**, `main.cove` and `expected.txt`: calls of `[[exact]]` functions that pass, printing their results: a literal, a same-typed variable, a `?:`, a `void *` parameter, an enumerator of the parameter's enum, a macro and a `constexpr` object. Its C compiles under the strict flags, which shows `[[exact]]` is not printed.
    - **`tests/run/str_literals/main.cove`**: add a generic `static void add_by_bound<T: Adder>(T t) { t.add_twice("w"); }`, called in `main` as `add_by_bound<Counter>(c);`. Its C compiles only when the literal converts to `Str`. `expected.txt` is unchanged.
    - **`tests/diagnostics/expression_types/`**:
        - line 39 now reports `'unsigned long'`, and its comment changes;
        - add `(4294967296).x;` (`long`), `(0xFFFFFFFF).x;` (`unsigned int`) and `(ip - ip).x;` (`long`);
        - with `enum F : unsigned char { B }` and `enum Big { SMALL = 1, HUGE = 3000000000 }` at file scope, add `B.x;` (`enum F`), `SMALL.x;` (`enum Big`) and `A.x;` (`int`, unchanged).

        Each new line gets its expected line.
    - **`tests/diagnostics/vector_types/`**: add `#define LANES 4` and `v[LANES]` on a `float<4> v`, which reports `lane 4 is past the last lane`.
    - **`tests/project/test_cove_test.sh`**:
        - the two `case_fails "conversion"` lines (293-296) expect `takes no conversion`;
        - in the `#include` case of `trustworthy-test-results`, the passing half stays, and the `equal<int>(test::opaque<unsigned long>(4294967296UL), 0)` half expects `takes no conversion`;
        - add a passing test file whose test holds `int narrow = test::opaque<long>(5); test::check(narrow == 5); test::equal<uint8_t>(test::opaque<uint8_t>(255), UINT8_MAX);`, with `import std::libc::stdint;`;
        - add `case_fails "does not hold exactly"` for `test::equal<uint8_t>(test::opaque<uint8_t>(1), UINT8_MAX + 1)`;
        - add `case_fails "takes no conversion"` for `test::equal<bool>(test::opaque<int>(2) != 0, true)`.
    - **`tests/std`**: `types_test.cove:144` and `:176` stay as they are (`UINT8_MAX` now fits `uint8_t`). Run `tests/std` through the guard, and fix each error it reports. Use the type argument the value has (`equal<size_t>` for a `len()`), or a cast where the test means a conversion. Do the same for the whole-file blocks of `README.md`, `docs/*.md` and `docs/std/*.md`.

16. **Documents**, as Documentation Impact lists.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/parse/ast.h` |
| Modify | `src/parse/ast.cpp` |
| Modify | `src/parse/parse_decl.cpp` |
| Modify | `src/parse/parser.cpp` |
| Modify | `src/parse/parser_internal.h` |
| Modify | `src/sema/symbols.h` |
| Modify | `src/sema/collect.cpp` |
| Modify | `src/sema/types.h` |
| Modify | `src/sema/types.cpp` |
| Modify | `src/sema/c_headers.h` |
| Modify | `src/sema/c_headers.cpp` |
| Create | `src/sema/check_constant.cpp` |
| Modify | `src/sema/check_internal.h` |
| Modify | `src/sema/check_expr.cpp` |
| Modify | `src/sema/check_compose.cpp` |
| Modify | `src/sema/check_impl.cpp` |
| Modify | `src/sema/check.cpp` |
| Create | `src/sema/check_exact.cpp` |
| Modify | `src/backend/emit_c.cpp` |
| Modify | `lib/std/test.cove` |
| Create | `tests/diagnostics/exact_parameters/main.cove` |
| Create | `tests/diagnostics/exact_parameters/expected.txt` |
| Create | `tests/errors/exact_placement/main.cove` |
| Create | `tests/errors/exact_placement/expect` |
| Create | `tests/run/exact_parameters/main.cove` |
| Create | `tests/run/exact_parameters/expected.txt` |
| Modify | `tests/run/str_literals/main.cove` |
| Modify | `tests/diagnostics/expression_types/main.cove` |
| Modify | `tests/diagnostics/expression_types/expected.txt` |
| Modify | `tests/diagnostics/vector_types/main.cove` |
| Modify | `tests/diagnostics/vector_types/expected.txt` |
| Modify | `tests/project/test_cove_test.sh` |
| Modify | the `tests/std` files the run reports |
| Modify | `docs/spec.md` |
| Modify | `docs/std/test.md` |
| Modify | `docs/rationale.md` |
| Modify | `docs/from-c.md` |
| Modify | `README.md` |
| Modify | `ARCHITECTURE.md` |
| Create | `.agents/ssot/exact-parameters.md` |
| Modify | `.agents/ssot/README.md` |
| Modify | `.agents/ssot/tests.md` |
| Modify | `.agents/ssot/c-headers.md` |

---

## Expected Behaviour

All are unit-testable through `make test`. In `tests/diagnostics/exact_parameters`, `static bool same<T: ops::Eq>([[exact]] T got, [[exact]] T expected)` stands in for `equal`, so every row of the table under "What converts" is a case. These cases come on top of the table:

- **Constants by value.**
    - `same<uint8_t>(b, UINT8_MAX)`: no error.
    - `same<uint8_t>(b, UINT8_MAX + 1)`: the constant message, `the constant 256`.
    - `same<int>(i, INT_MAX + 1)`: the cannot-tell message, the argument's value.
    - With `enum Implicit { P = 5, Q, R }`, `same<uint8_t>(b, R)`: no error, as `R` is 7.
    - With `enum Chain { FIRST = 250, SECOND = FIRST + 10 }`, `same<uint8_t>(b, SECOND)`: the constant message, `the constant 260`.
    - With `constexpr int TEN = 10;`, `same<uint8_t>(b, TEN)`: no error. `same<uint8_t>(b, LIMIT)`: the constant message, `the constant 300`.
    - `same<uint8_t>(b, SIXTEEN)` and `same<uint8_t>(b, (uint8_t)300)`: no error, since the cast's value is 44.
    - `same<int>(i, (int)3000000000u)`: the cannot-tell message, the argument's value.
- **An enum above `INT_MAX`.**
    - `take_int(HUGE)`: the constant message, `the constant 3000000000`.
    - `same<long>(l, HUGE)` and `take_int(SMALL)`: no error.
    - `SMALL.x` reports `'enum Big'` (`expression_types`).
    - With `enum Sized { WORD = sizeof(int) }`, `take_int(WORD)`: the cannot-tell message, the argument's value.
- **Calls.**
    - `take_int(l)`: error, argument 1.
    - `p.move_by(l)` with `impl Point { void move_by([[exact]] int dx) {…} }`: error, argument 1.
    - `(void)Pick::pick(&p, l)` with `trait Pick { int pick([[exact]] int v); }`: error, argument 2.
    - A bound call `t.pick(l)` in `static int via<T: Pick>(T t, long l)`: error, argument 1 of `pick`.
    - `auto fp = take_int; fp(l);`: no error (a pointer call).
- **Structs and vectors.**
    - `same<Point>(p, p)` with `impl ops::Eq for Point`: no error.
    - `same<Point>(p, pp)` with `Point *pp`: error, `'struct Point *'` against `'struct Point'`.
    - `put(i4)` with `static void put([[exact]] float<4> v)` and `int<4> i4`: error.
- **Enums.**
    - `paint(RED)` with `static void paint([[exact]] enum Color c)`: no error.
    - `paint(0)`: error, converts; a constant fits arithmetic types only.
    - `shrink(ONE)` with `[[exact]] enum Small s`: no error.
    - `take_int(ONE)`: no error, as its value 1 fits.
    - `take_int(k)` for a variable `enum Color k`: error, `'enum Color'`.
- **Typedefs and qualifiers.** `same<Index>(i, ci)` with `typedef int Index;` and `const int ci`: no error.
- **Cannot see a type.** `take_int(TWICE(i))` with `#define TWICE(x) ((x) * 2)` in the file: the cannot-tell message, the argument's type.
- **Placement.**
    - Checker: `typedef void Handler([[exact]] int v);` and `static void (*hook)([[exact]] int v);` each get the checker's placement message at the attribute.
    - Parser: `static void after(int v [[exact]]) {}` gets the parser's message (`tests/errors/exact_placement`).
- **Traits.** `impl Pick for Point { int pick(int v) {…} }`: `'pick' does not match trait 'Pick': its parameter 'v' is [[exact]] in one and not in the other (spec 7.13)`.
- **Types.** In `expression_types`:
    - `(sizeof i).x` reports `'unsigned long'`, and `(ip - ip).x` `'long'`;
    - `(4294967296).x` reports `'long'`, and `(0xFFFFFFFF).x` `'unsigned int'`;
    - `B.x` of `enum F : unsigned char { B }` reports `'enum F'`.
- **Shared evaluator.**
    - `v[LANES]` with `#define LANES 4` on a `float<4>`: `lane 4 is past the last lane` (`vector_types`).
    - The existing index-designator tests in `compose_initializers` give the same lines.
- **std::test** (`test_cove_test.sh`):
    - `test::equal<int>(test::opaque<unsigned long>(4294967296UL), 0)` and `test::equal<int>(test::opaque<double>(3.9), 3)` fail `cove test` with `takes no conversion`.
    - `test::equal<uint8_t>(test::opaque<uint8_t>(1), UINT8_MAX + 1)` fails with `does not hold exactly`.
    - `test::equal<bool>(test::opaque<int>(2) != 0, true)` fails with `takes no conversion`.
    - `test::equal<uint8_t>(…, UINT8_MAX)`, `test::equal<size_t>(v.len(), 5)` and `test::equal<const void *>(&n, &n)` pass.
- **Test code.** A test file with `int narrow = test::opaque<long>(5);` compiles: test code keeps C's conversions. A test file that `#include`s a header with a narrowing conversion compiles.
- **Bound literal.** `add_by_bound<Counter>(c)` in `tests/run/str_literals` compiles and prints nothing new.
- **Cache.** A second `cove check` of the step-5 scratch file gives the same answer from `cove-c-headers.cache` (manual, as Verification says).

---

## Verification

- `make`; `make test` only through the memory-guarded wrapper (`guarded-test.sh` from `/home/jika/.claude/projects/-home-jika-cpp-covelang/memory/guarded-test-runs.md`, `run_in_background`, one heavy run at a time). It covers:
    - the new diagnostics, errors and run tests;
    - `expression_types`, `vector_types`, `compose_initializers` and `str_literals`;
    - `test_cove_test.sh`;
    - `tests/std` in its three modes;
    - every document's whole-file blocks.
- The cache check of step 5, by hand: `cove check` twice, then once more after deleting `cove-c-headers.cache`, gives the same diagnostics each time.
- Budget: `git diff <base> -- src/ | grep '^+' | grep -v '^+++' | grep -vE '^\+\s*(//|/\*|\*|$)' | wc -l` minus the same count for `^-` lines is at most 270, `<base>` being the tip this branch starts from. The same count for `lib/` is at most 2.
- `grep -rn 'Wconversion' src/ docs/spec.md docs/std/test.md .agents/ssot/tests.md` prints nothing, and `grep -n index_value src/sema/check_compose.cpp` prints nothing.
- `make docs` builds with `--strict`, with the new spec anchor `#713-exact-parameters` and the rationale anchor `#exact-parameters`.

---

## Documentation Impact

- **`docs/spec.md`**:
    - New **7.13 Exact parameters**, after 7.12, holding:
        - the four rules of "What converts" as a numbered list, and the leaf rule for parentheses and `?:`;
        - the constants Cove evaluates: the evaluator table in the reader's words, enumerators' implicit values and types, and Unsure as "cannot tell";
        - the other errors: spec 8.4's, and "cannot tell";
        - "Which calls are checked": pointer calls are not checked, and traits and impls agree;
        - "Where `[[exact]]` may be written";
        - ten rows of the worked table, with `same` in place of `equal`, the `UINT8_MAX` and `HUGE` rows among them;
        - a `cove` fragment declaring `bool same([[exact]] long a, [[exact]] long b);`.
    - 7.1: the Cove attributes that `trustworthy-test-results` lists gain `exact`.
    - 7.8: the bullet "In a test build a narrowing conversion…" becomes "`std::test`'s `equal`, `equal_text` and `equal_c_text` take their arguments as they are: their parameters are `[[exact]]` (7.13)."
    - 3.3: where an impl must have the trait's constness, one sentence adds that it must also have the trait's `[[exact]]` parameters (7.13).
- **`docs/std/test.md`**: the Conversions section is rewritten.
    - The three checks' parameters are `[[exact]]` (spec 7.13), so a check compares values as they are.
    - It has a table of the rows of "What converts" that a test meets, each with its result and fix: `equal<int>(n, 5)`, `equal<size_t>(n, 5)`, `equal<uint8_t>(b, 300)`, `equal<uint8_t>(b, UINT8_MAX)`, `equal<unsigned>(u, -1)`, `equal<bool>(f, 2)`, `equal<float>(x, 0.1)`, `equal<char>(c, 'a')`, `equal<const void *>(p, q)` and `check(i == 1)`.
    - The rule covers every module, generic and `inline` copies included, while test code otherwise converts as C does.
    - The two "known gap" rows and the sentence about copies and helper modules go.
    - The Checks table's `equal` row adds "its arguments take no conversion".
- **`docs/rationale.md`**: a new section **Exact parameters**, after Benchmarks:
    - what, in one paragraph;
    - a Cove call of `same` beside its generated C, which is unchanged and has no attribute;
    - **Why**: a compare after a silent conversion can pass by accident; the checker already sees every argument; a constant says its value, and its type is an accident of spelling (C has no literal of type `uint8_t`) or of a header (`UINT8_MAX` is an `int`), so constants are judged by value;
    - **Cost**: none at run time; at compile time, one comparison per marked argument and one libclang evaluation per typed macro, kept in the header cache;
    - **Not chosen**:
        - `-Wconversion` pragmas around test code: they missed `bool`, signedness, copies and helpers, and made every conversion in test code an error;
        - a rule for `std::test`'s checks only;
        - a rule on every generic parameter;
        - allowing conversions that keep every value;
        - judging named constants by type, which made `equal<uint8_t>(b, UINT8_MAX)` an error;
        - asking the C compiler for constant values, through `constexpr` compound literals.
- **`docs/from-c.md`**, C patterns table: a row "An `ASSERT_EQ` macro with a `_Generic` check of its operands, or `-Wconversion` around tests" | "`[[exact]]` parameters, as `test::equal` has" | [Exact parameters](rationale.md#exact-parameters).
- **`README.md`**, feature list after Tests: "- Exact parameters: `[[exact]]` makes a call that would convert an argument an error, so `test::equal<int>` of a `size_t` does not compile, while `test::equal<uint8_t>(b, UINT8_MAX)` does ([why](docs/rationale.md#exact-parameters))."
- **No tour change**: the tour's test, `equal<float>(distance(a, b), 5)`, still compiles, and the tour says nothing about conversions.
- **`ARCHITECTURE.md`**:
    - item 2: `parse_attribute`'s `on_parameter` and `[[exact]]` error, and `Enumerator::owner`;
    - item 3: `Symbol::enumerator`;
    - item 4:
        - `check_argument_conversions` as the place where each argument meets its parameter: the literal becomes a `Str`, then the exact rule or spec 8.4's applies;
        - `check_constant.cpp` (`constant_value`, `enum_values`, `enumerator_type`), and its uses in `record_index` and the lane check;
        - `check_exact.cpp` (`check_exact_argument`) and `holds_integer`;
        - `check_derived_exprs`' placement error, and the trait match in `check_trait_function`;
        - the types of `sizeof`, a pointer difference, an integer literal and an enumeration constant;
        - the sentence about `convert_literal_arguments` names `check_argument_conversions`;
    - item 6: `type_macros` evaluates each typed probe (`clang_Cursor_Evaluate`), `record` takes enumeration constants' values, `CName::constant`, and the cache's `constant` field;
    - item 8: the sentence about the pragmas in `emit_module_source` goes.
- **`.agents/ssot/exact-parameters.md`** (new), with three sections:
    - Decisions: the user's decisions above (2026-11-30);
    - Plan choices: each of the report's choices;
    - Known gaps: none, with the rules of Non-Goals named as rules of spec 7.13.

    Its line in `.agents/ssot/README.md`: "[Exact parameters](exact-parameters.md): `[[exact]]` on a parameter: its argument has its type, a constant fits by value (literals, enumerators, `constexpr`, macros, their arithmetic); `std::test`'s three value checks use it; calls through pointers unchecked."
- **`.agents/ssot/tests.md`**:
    - Decisions gains "Check arguments (2026-11-30): the conversion rule moves into Cove's checker and the pragmas go (user decision), through `[[exact]]` ([exact-parameters.md](exact-parameters.md))".
    - The plan choice "`-Wconversion` without `-Wsign-conversion` on test code only" goes, and so does the conversion gap.
- **`.agents/ssot/c-headers.md`**: Plan choices gain "object-like macros and enumeration constants carry their integer value, from `clang_Cursor_Evaluate` on the type probe, in the header cache".

---

## Potential Challenges

- **New errors in `tests/std` and the documents.** The rule is stricter than the pragmas (signedness, widening, `bool`). Fix each error with one of the table's fixes, never by marking fewer parameters.
- **The `sizeof` type reaches other rules.** A generic body that assigns `sizeof` to a `T` now gets spec 8.4's error, which it always should have. Run the whole suite before judging a new error a regression.
- **`clang_Cursor_Evaluate` and `static __auto_type`.** If libclang 18 does not evaluate a `VarDecl` cursor whose initializer is a constant, evaluate the probe's initializer cursor instead: `visit_paren` already finds its parenthesized expression. Check with the step-5 scratch file.
- **`__int128` under `-pedantic`.** `__extension__` on the typedef keeps clang++ quiet, as `emit_c.cpp`'s generated `int128_t` does. Streams have no `__int128`, hence the two cache helpers.
- **`strtod` reads the C locale.** Cove never calls `setlocale`, so `.` is the decimal point; keep it so.
- **Enumerator pointers.** `Symbol::enumerator` points into `TagDecl::enumerators`, which no stage resizes after parsing.
- **`check_trait_function` returns early** on the earlier mismatches. Put the exact check after `const_self`, so one message is given per impl function.
- **The designator change** gives spec 5.5's mixing check more indexes: a mix it did not see before, through a macro index, is a correct new error.

---

## Critical Files

- `src/sema/check_expr.cpp`: `check_type_parameter_conversion`, `check_argument_conversions` and `convert_literal_to_str` (the precedents); `integer_literal_type`, `name_type`, `sizeof_type`, `index_type` and `call_type`.
- `src/sema/check_compose.cpp:115-170, 362`: `index_value` and `record_index`, the evaluator's first user.
- `src/sema/c_headers.cpp`: `type_macros`, `visit_probe`, `expansion_type`, `record`, `read_entries` and `write_entries`; `plans/checked-names-and-calls.md` for its changes to these.
- `src/sema/check.cpp`: `is_discardable` and `called_function` (the attribute precedent), `check_group` and `check_derived_exprs`.
- `src/sema/check_impl.cpp`: `member_call_type`, `bound_method_call_type`, `trait_call_type`, and `check_trait_function` (the `const_self` precedent).
- `src/sema/types.cpp`: `lane_size`, `integer_rank`, `is_unsigned_builtin`, `common_arithmetic`, `promoted` and `same_type`.
- `src/parse/parser.cpp:509-560`: `parse_attributes`, and `parse_attribute` with its `[[vector]]` error.
- `src/backend/emit_c.cpp:874-990`: the pragmas and `emit_module_source`.
- `lib/std/test.cove`; `plans/trustworthy-test-results.md`, for what it leaves in `emit_c.cpp` and `test_cove_test.sh`.
- `docs/spec.md` 5.5, 7.7, 7.8, 8.4; `docs/std/test.md` Conversions.

---

## Non-Goals

These limits are rules of spec 7.13, each stated there or in `docs/std/test.md`. None leaves a result wrong or silent:

- **Calls through function pointers** are not checked: a pointer's type has no attributes, just as C's `[[nodiscard]]` is not part of a type.
- **Constants outside the evaluator are judged by their type.** These are a `sizeof`, a `?:` of constants inside arithmetic, a floating constant expression other than a literal, and a macro defined on the command line (`-DN=5`, which no header defines and libclang's probe does not see). Where the type does not match, the message names the type; where it is unknown, Cove says it cannot tell.
- **`char` holds 0 to 127, and `long double` what `double` holds.** The rule is the same on every 64-bit target, so a test that compiles on one compiles on all. A character constant above 127 is judged by its type, `int`, except for a `char` parameter.
- **An argument Cove sees no type for** gets the "cannot tell" error, which a cast answers. Examples are a function-like macro's result, a prefixed character or string literal, a `_BitInt` or decimal-float literal, and a decimal literal above `LONG_MAX`.
- **Constants without a C value** get the "cannot tell" error: signed overflow, division by zero, a bad shift, or an enumerator of an enum whose type depends on a value Cove cannot compute. C gives them no value either; the C compiler warns about the first three.
- **Qualifiers below the top level and a function pointer's parameter types are not compared** (`same_type`). C requires them to match, and the C compiler reports a mismatch at the same line.
- **Out of scope:** `[[exact]]` on other `std` functions, since only the checks need it now; folding constants anywhere else, such as array sizes, `static_assert` and `case` labels, which keep their C meaning.

---

## Notes

[^budget]: Estimated shares in code lines:

    | Part | Lines |
    |---|---|
    | parser and AST | 7 |
    | collection | 2 |
    | `types.cpp` | 30 |
    | `c_headers.cpp` | 29 |
    | `check_constant.cpp` | 125 |
    | `check_exact.cpp` | 50 |
    | `check_expr.cpp` | −5 (the `convert_literal_arguments` pass, 15, removed) |
    | `check_compose.cpp` | −30 (`index_value` moved into the evaluator) |
    | `check_impl.cpp` | 10 |
    | `check.cpp` | 20 |
    | `check_internal.h` | 14 |
    | `emit_c.cpp` | −13 |

    That is about 240, after about 75 removed lines: the pragmas and their parameter, trustworthy's `#include` step, the literal pass, `index_value` and the lane `strtoull`. The restructurings in it:

    - constant values, with one evaluator for checks, designators and lanes, and libclang values for macros and header enumerators: 150;
    - the types of `sizeof` and a pointer difference: 3;
    - C23's literal types: net 0, a rewrite;
    - enumerator types: 6;
    - the literal-to-`Str` move: net −13.

    Precedents: `trustworthy-test-results` budgeted 170 code lines, and `cove-test` 420.

[^why-attribute]: Three shapes were weighed.

    - **A rule for `std::test`'s checks only.** The compiler would need to know which parameters of which check are compared values, and which are conditions or formats: a list per function. A user's own check helper, which `trustworthy-test-results` makes a check by its `Outcome` result, would get the rule on parameters that are not compared values.
    - **A rule on every parameter of type `T` in a generic.** It would change every generic call in the language, `v.push(i)` on a `Vec<long>` included.
    - **The attribute**, chosen. It records the information where it exists, at the parameter's declaration, gives one rule for every case, and lets user helpers opt in. It needs no syntax beyond C23's attribute on a parameter. Its cost is a spec section and one Cove attribute name.

[^libclang-values]: libclang evaluates the probe with clang's own constant evaluator, the C compiler's front end, so a macro's value is the one gcc and clang compute, `-D` flags and target macros included. That is why its values are cached under the same key as its types: the libclang version, the cove executable, and the flags.

[^one-evaluator]: The checker had no constant folding beyond literals. `index_value` read only integer literals, the lane check only `strtoull` of a literal, and `decimal_count` reads a lane count, which spec 7.11 requires to be a decimal literal, so it stays. The new evaluator takes over the first two, so there is one place that knows C's integer constants. Asking the C compiler instead, through a `constexpr` compound literal per argument, was rejected: clang 18 lacks C23 `constexpr` objects, and its answer would be a C error rather than a Cove one at the argument.

[^cannot-tell]: The checker gives the unknown type both to what it cannot see and, after an earlier error, to what it gave up on. A "cannot tell" error after another error is true, but may be noise; the build has failed by then anyway. Passing an argument of unknown type silently would let `equal<int>(MACRO(x), 3)` compare a converted value unnoticed.

[^pointer-calls]: Rejecting the address of a function with `[[exact]]` parameters was considered and rejected. Taking it is ordinary C (`mock` takes such addresses), and C's own attributes on declarations, `[[nodiscard]]` among them, work the same way. Spec 7.13 states the limit.

[^lp64]: `size_t` and `ptrdiff_t` are `unsigned long` and `long` on every LP64 target, which is every target Cove builds for (`.agents/ssot/target-files.md`: 64-bit platforms only). The header reader could record `__SIZE_TYPE__` from libclang instead, but a module with no `import c` reads no header, and the result would be the same type.

## Implementation Notes

1. **`check_argument_conversions` is `check_call_arguments`** (drift, adapted): checked-names-and-calls renamed it and made it take the call, and every call form already reaches it, the field branch of `member_call_type` included. It gains the plan's `declarations` parameter; the literal conversion and the exact rule run in its loop as step 7 says.
2. **`holds_integer` takes the type, not its `BuiltinKind`** (deviation): `_BitInt(N)` (bit-precise-and-complex types, landed earlier) keeps its width in `SemType::bits`, which a kind cannot carry. `integer_width` and `is_unsigned_builtin` leave the anonymous namespace of `types.cpp` for it and for the evaluator's wrapping, rather than repeating the LP64 widths through `lane_size`.
3. **Function-like macro calls have libclang's types** (unseen-c-types, adapted): `offsetof(Point, x)` is an `unsigned long`, so `same<int>(i, offsetof(Point, x))` is the "converts" error, not "cannot tell", and `take_int(TWICE(i))` passes as an `int`. The cannot-tell row of the diagnostics test is a call libclang types as `_Float16`, which Cove does not model; the error then gives the reason `_untyped_calls` keeps, the one `note_untyped_call` warns with, in parentheses after "the argument's type".
4. **A cast of an operand whose value Cove does not evaluate gives None** (deviation, my choice pending the user's review): the plan's table keeps an operand without a value the same through a cast, but the cannot-tell message advises a cast, which would then not help: `(size_t)INLINE_CAPACITY`, an enumerator `= 3 * sizeof(size_t) - 2`, stayed unknown (tests/std's string_test). The cast gives the result its type, which then decides. After audit round 1 this applies only to a value Cove does not evaluate: a cast of a constant C gives no value (`(int)(INT_MAX + 1)`) or a value that differs by target keeps its error, and a cast of a known value that a signed type does not hold differs by target, as the plan says (`(int)3000000000u`).
5. **Enums in arithmetic** (beyond the plan): `TypeTable::promoted` makes every enum `int`, which is wrong for a fixed underlying type such as `unsigned long`. The evaluator computes with an enum's fixed underlying type (`integer_type_of`), and an operand of a Cove enum without one, whose compatible type is the implementation's (gcc picks `unsigned int` when no value is negative), differs by target; one of a C enum, whose underlying type Cove does not keep, is not evaluated. Fixing `promoted` itself, by recording an enum's underlying type on its tag, would delete this workaround but reaches every arithmetic rule of the checker (audit advisory); the user decided on 2026-12-01 that plan C records each enum's underlying type, so the workaround stays until plan C (.agents/ssot/exact-parameters.md, Known gaps). A conversion to such an enum is Known only from 0 to `INT_MAX`, the values every choice represents alike; the plan treated it as `int`, which gives `(enum Color)-1` the value -1 where gcc gives 4294967295.
6. **None over a missing value**: the plan says an Unsure operand makes the whole Unsure and a None one None, without saying which wins when both meet; an expression with an operand that is no constant is no constant, so None wins and the type judges it. Otherwise the first operand without a value gives the whole its reason.
7. **Enumerators while their enum is built**: C23 6.7.2.2 gives a constant inside its own enumerator list the type `int` when its value fits, or the fixed type; `enumerator_value` does so, and has a value Cove does not evaluate when one does not fit while the list is being built, as its type is then the expression's.
8. **One character reader**: `single_character` (in `check_constant.cpp`, declared in `check_internal.h`) serves both the evaluator's character constants (Known when the byte is at most 127) and rule 1's one-character test, instead of the plan's `character_value` and `one_character`. `integer_literal_value` also drops C23's digit separators, which the lexer accepts, so `1'000` keeps a type. `fits_floating` reads a hexadecimal literal's `f` as a digit unless it follows the exponent.
9. **The trait mismatch** names an unnamed parameter by its written position (`its parameter 2`); `self` is parameter 0 of a method, so a method's written position is its index.
10. **tests/std fixes** (step 15): string_test's `equal<size_t>(INLINE_CAPACITY, 22)` casts, per item 4; ascii_test's `(char)0xC3` arguments, a conversion whose value differs by target, are `'\xC3'`, which rule 1 accepts for `char`; vec_test's `equal<int>` of a `char` lane is `equal<char>`. The documents' examples needed no change.
11. **`emit_c.cpp`** also drops its `#include "lex/lexer.h"`, which only the `#include` step used. The plan's `is_include_line` was never added (trustworthy-test-results used the lexer's `is_include_directive`).
12. **Tests**: tests/run/exact_parameters uses `static constexpr`, since an exported file-scope `constexpr` object prints `extern const int main__STEP;` in its header and a `constexpr` definition in the `.c`, which gcc rejects (FOUND LATER, at the base). The diagnostics test adds `take_int((int)WORD)`, which passes (item 4). The step-5 cache check was run by hand: the same diagnostics from a cold run, a warm one, and one after deleting `cove-c-headers.cache`.
13. **Size** (overrun, my choice pending the user's review): `src/` grows by 647 code lines net (757 added, 110 removed, by `## Verification`'s formula against ec1818d, after every audit fix, item 17's included) against the hard budget of 270, and 1,075 in all against about 450; `lib/std/` by 0 code lines (3 changed). By file, net code lines: `check_constant.cpp` +299 (estimate 125: the evaluator with its own operators, shifts and conversions over 128 bits with unsigned wrapping, the three reasons a constant has no value, enumerators' values and C23 types, `constexpr` objects, the enum fixed-type handling of item 5 and `single_character`), `check_exact.cpp` +131 (estimate 50: the rules, the `?:` branch check, the floating rule, five messages), `types.cpp` +90 (estimate 30, of which about 30 are `index_value`'s body moved from `check_compose.cpp`, −27 there, and `holds_every_value` and `decimal_text` about 30), `c_headers.cpp` +55 (estimate 29: the probe's and enumerators' values and enum types, the cache fields), `check_internal.h` +27, `check.cpp` +21, `check_impl.cpp` +11, `emit_c.cpp` −11. Every line serves the plan's design, a deviation above or an audit fix.
14. **Verification**: `make test` through the guard passed, 431 passed and 0 failed after the evaluator's commit, 434 passed and 0 failed with the whole branch, and 436 passed and 0 failed after audit round 1's fixes, again after round 2's, and again after item 17's at the final tip. `mkdocs build --strict` (the main tree's venv) finds the anchors `#713-exact-parameters` and `#exact-parameters`; it fails on two warnings about list items in spec.md that the start point already has (FOUND LATER, not this branch's).
15. **Audit round 1 fixes**, each with the rule it changes and who reads it:
    - **A `?:` branch keeps its value through the `?:`'s type** (BLOCKING 1; the plan's leaf rule said the result is a branch's value, but C converts it to the `?:`'s type first, so `same<long>(l, f ? 1u : -1)` passed with 4294967295). Invariant: a leaf passes only when every conversion between it and the parameter keeps its value. `check_exact_argument` checks each branch against the `?:`'s type, a constant by `holds_integer`, another by `holds_every_value` (new in `types.cpp`), before the branch's own rules; a branch that fails gets its own message, `has a branch, the constant -1, that its '?:' converts to 'unsigned int'`. Readers: only `check_exact_argument`. Spec 7.13's leaf sentence says so.
    - **A header's enumeration constant counts for rule 1** (BLOCKING 2): `CName::enum_type`, the enum `record` finds as the constant's semantic parent, kept in the header cache after the constant field, so `c_paint(C_RED)` passes an `[[exact]] enum c_color`. Readers: rule 1 in `check_exact_argument`; the cache key holds the cove executable, so an older cache is not read.
    - **A constant without a value says why** (BLOCKING 3): `ConstantValue::State` replaces Unsure with Undefined (signed overflow, division by zero, a shift by a bad count, a left shift of a negative value), Implementation (a conversion to a signed type that does not hold the value, a right shift of a negative value, arithmetic on a Cove enum without a fixed type) and Unevaluated (what Cove does not evaluate: `sizeof` in an enumerator, a header enum in arithmetic, a 128-bit result WideInt cannot hold). Each has its own message; only Unevaluated advises a cast, and only its cast gives None (item 4). Unsigned arithmetic now wraps on the 128 bits (`fit_bits`), so `UINT64_MAX * UINT64_MAX` is 1 as in C rather than an overflow. Invariant: every message names the actual reason a constant has no value. Readers: `fits_as_constant`, `cast_constant`, `enum_values`, `enumerator_value`, `record_index` and the lane check (both read Known only).
    - **A `long double` literal is judged by its type** for a narrower parameter (BLOCKING 4): `same<double>(d, 0.5L)` said 0.5 is not held; it now says `long double` converts to `double`, which is true whatever the value. Spec 7.13's floating sentence says so.
    - **Tests** (BLOCKING 6): tests/errors/compose_index_constant pins the mixing error of spec 5.5 through a macro index, which the base did not see; the diagnostics test gains a block-scope declaration's placement error, a header enum (`colors.h`), the `?:` rows, the reasons, the unsigned wrap and the `long double` literals.
    - Advisories taken: `int [[exact]] v` is the parser's error, as `on_parameter` holds only before every other specifier (tests/errors/exact_after_type); `decimal_text` in `types.cpp` serves both the messages and the header cache; docs/std/test.md has a `NULL` row and the three reasons; `exact-parameters.md` records the header-macro overflow as a known gap; the nits (include, doc comment wrap, documented literals).
    - Not taken: BLOCKING 5, the size, is the user's (item 13); the nested type-parameter message (`T *` against `int *` gets the "converts" message, which is true); `enum_constants_type` scanning the enum per use.
16. **Audit round 2 fixes**, each with the rule it changes and who reads it:
    - **A `?:` branch of the `?:`'s own type is kept** (BLOCKING A, a regression of round 1's fix: `holds_integer` holds nothing of an enum type, so `shrink(f ? ONE : ONE)` and `same<long>(l, f ? SMALL : HUGE)` got a false branch error). Invariant: a branch whose type is the `?:`'s converts not at all. Reader: `check_exact_argument`. The diagnostics test pins both, and the non-constant form of the message (`f ? i : 1u`).
    - **`(*f)(x)` is a call through a pointer again** (BLOCKING B: round 1's advisory change of `called_function` reached must-use, `[[inline]]` and forwarding, whose readers of the callee, `callee_ident` and the printer's inline call, still saw only a name). The change is reverted, and spec 7.13 and exact-parameters.md say that `(*f)(…)` and `(&f)(…)` are calls through a pointer and not checked, which C's own meaning gives them (the operand of `*` decays to a pointer). Invariant: `called_function` finds a callee only where every reader of the callee finds it too. The diagnostics test's `(*take_int)(l)` now pins that it gives no error.
    - **A cast whose result WideInt cannot hold gives None** (BLOCKING C): `(uint128_t)-1` is the cast's type, which decides, rather than a cannot-tell error advising the cast it already is. Reader: `cast_constant` only. Spec 7.13 names the 128-bit case among what Cove does not evaluate.
    - **The header cache's new fields are tested warm** (BLOCKING D): tests/project/test_c_header_cache.sh compares a cold and a warm run of an `[[exact]] enum c_color` call and a macro constant.
    - **FOUND LATER taken, my choice pending the user's review** (a two-line exact fix): `INT_MIN % -1` had the value 0; C23 6.5.5 leaves `%` undefined where `/` is, so `arithmetic` checks the quotient a signed type must hold for both. The diagnostics test pins it.
    - Advisories taken: the parser's message says "before a parameter's type and its other specifiers"; `fits_as_constant`'s doc comment names the three reasons; `unsure` is `without_value`; the spec's header-enum wording names a fixed underlying type. Not taken: the messages listing every cause of their class, `!` of an enum and complex `?:` branches, corner cases a later plan can refine.
17. **After the audit's cap** (round 3, the final round, was the last; these changes are unreviewed, my choice pending the user's review, each a small exact fix of output that was false):
    - **A `?:` with an enum branch beside another type** (round 3's BLOCKING 1, from round 1's fix): its type came from `TypeTable::common_arithmetic`, which promotes every enum to `int`, so `same<unsigned long>(n, f ? BIGV : 0)` with `enum Wide : unsigned long` got a false branch error naming `int`. `check_exact_branches` (the branch loop, now a function of its own) computes such a `?:`'s type from each enum's fixed underlying type (`integer_type_of`), and for an enum without one beside another type, whose type the implementation chooses, reports that. Invariant: the type a branch is checked against is the `?:`'s type in C. Reader: `check_exact_branches` only; the root, `promoted`, stays until plan C (item 5).
    - **`_BitInt(N)` wider than 128 bits** (round 3's BLOCKING 2): its arithmetic overflowed WideInt and shifted past 128 bits, undefined in the compiler; `computing` makes an operand of such a type Unevaluated, so the operators never see one, and a cast of the result decides by its type (item 4).
    - **`&&` and `||` short-circuit** (round 3's BLOCKING 3): `0 && 1 / 0` and `1 || INT_MAX + 1` are constants with the values 0 and 1 (C23 6.6), not "has no value"; an operand that is no constant still makes the whole no constant, as C requires of an integer constant expression.
    - The Implementation message says "implementation-defined" rather than "differs by target" (round 3's advisory: gcc and clang compute these alike everywhere), and spec 7.13 names every header enum's constant in arithmetic. The diagnostics test pins all of these; `make test` through the guard passed after them (item 14).
    - Not taken (round 3's advisories): header enums' integer types recorded from `clang_getEnumDeclIntegerType` (with item 5's question), `!HUGE` and `HUGE == HUGE`, the header-macro overflow gap, a null pointer constant `0` in a `?:` branch, the lane number printed beyond 64 bits.
18. **Post-cap review fixes (2026-12-01)**, after rebasing onto trustworthy-test-results' fix-ups (conflicts in the header cache's `macro` line, now `<roles> <uses> <directive> <constant> <enum type>`, in `emit_module_source`, where the removed test-code pragmas sat beside checked-macro-calls' `saved_macros`, and in ARCHITECTURE.md and .agents/ssot, all kept; no code of this branch served an `#include` in a body):
    - **Unsigned operands are exact** (cornerstones report, phase 7 #2): `binary_constant` converted an operand to a common type of `unsigned __int128` with `fit()`'s state dropped, so a negative operand was 0. After the review round, an unsigned common type's operands are its bits (`wrapped_bits`), compared and divided as unsigned, so `-1 < (uint128_t)0` is 0 and `(uint128_t)5 % -1` is 5; only a result from 2 to the 127 up is Unevaluated, spec 7.13's existing rule.
    - **`!`, `&&` and `||` judge their operands' values as they are** (#3), not through `computing`, so `HUGE || 1 / 0`, `!HUGE` and `(_BitInt(200))1 || 0` have C's value; `logical_constant` takes them from `binary_constant`, and `comparison` loses its logical arm. Spec 7.13 says so; a header enum's macro constant pins the C-enum case.
    - **The Implementation state's doc comment** (#5) says the implementation chooses, not that the value differs by target.
    - **The enum model** (#1, #4) waits for plan C by the user's decision; items 5 and 17 and exact-parameters.md's known gaps say so.
    - Review round (one, read-only): its BLOCKING finding, cannot-tell for operands whose bits Cove holds, is the exact computation above. Advisories taken: the header-enum rows, the gap's arithmetic case, stale comments, `logical_constant`, the spec wording. Not taken: the `-e`, `~e` and shift operands' conversions to their promoted type, whose state is always Known but for an enumerator outside its fixed underlying type, which C rejects and Cove does not yet (a candidate for plan C, which records that type).
