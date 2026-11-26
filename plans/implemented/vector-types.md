---
depends-on: [int128-types]
---

# Vector Types — Implementation Plan

## Overview

Cove gains built-in vector types: a fixed number of lanes of one arithmetic type, with C's operators applied lane by lane, `xyzw` swizzles, spreading inside brace lists, and a `bool` from `==` and `!=`. They lower to the GCC and Clang `vector_size` extension, which both compilers turn into SSE, AVX or NEON code. A typedef declares one, in Cove's lane-counting form or in C's byte-counting form:

```cove
typedef float Vec2 [[vector(2)]];
typedef float Vec3 [[vector(3)]];              // 3 lanes, stored as 4
typedef float Vec4 [[vector(4)]];
typedef float V8f [[gnu::vector_size(32)]];    // C's form: 32 bytes, 8 lanes

Vec4 v = { 1, 2, 3, 4 };
Vec3 p = v.xyz;                 // swizzle read
v.zx = (Vec2){ 9, 8 };          // swizzle write
Vec4 h = { p, 1 };              // spread: (1, 2, 3, 1)
if (h == v) { … }               // one bool: every lane equal
```

Today the frontend sees a `[[gnu::vector_size(n)]]` typedef as its lane type (a `float`) and a header's `__m256` as unknown, so generics and impls on them produce wrong C ([research/vector-types.md](research/vector-types.md) section 3; the known-gaps paragraph of [CLAUDE.md](CLAUDE.md)). The change adds one semantic type kind, `SemKind::Vector` ([src/sema/types.h:22](src/sema/types.h#L22)), made from a typedef's attribute or from libclang's vector types ([src/sema/c_headers.cpp:394](src/sema/c_headers.cpp#L394)). It extends the operators ([src/sema/check_expr.cpp:377](src/sema/check_expr.cpp#L377)), member lookup ([src/sema/check_expr.cpp:683](src/sema/check_expr.cpp#L683)), brace lists ([src/sema/check_compose.cpp:278](src/sema/check_compose.cpp#L278)), impl heads, generics and the printer. Where a lowering must evaluate an operand once and read it several times, it stores the operand in a temporary declared before the statement, as `??` and `?.` already do (spec 7.4). Matrix types are a later plan and are not ruled out: a matrix will likely be a struct of column vectors. The `std::math` module is a follow-up plan (see [Non-Goals](#non-goals)).

**Size budget (hard).** About 300 lines of code in `src/`, about 485 with this repo's doc comments and blank lines (per-file estimate in [Addendum: Size estimate](#addendum-size-estimate)). Limits for `git diff --shortstat <base> -- src/`, where `<base>` is the commit the implementation branch starts from (after the int128-types merge): **at most 540 insertions and at most 500 lines of net growth.** If the implementation passes either limit, stop and report instead of trimming by special cases.

---

## Architecture Decisions

### Made by the user (2026-11-26)

1. The frontend understands C's `[[gnu::vector_size(bytes)]]` on a typedef, and Cove adds `[[vector(lanes)]]`, `typedef float Vec3 [[vector(3)]];`, printed as `gnu::vector_size` with 3 lanes rounded up to 4.
2. A 3-lane vector is a 4-lane vector in C (16 bytes, alignment 16 for `float`); no swizzle, subscript or reduction reaches the fourth lane. Packed storage stays `float[3]` or a struct.
3. `==` and `!=` on two vectors give one `bool` (all lanes equal, any lane differs). `<`, `<=`, `>`, `>=` give C's lane mask, typed as the integer vector of the same lane width and count.
4. Scalar broadcast follows gcc's rule (a scalar that converts without loss); the result has the vector type.
5. Swizzles use only `xyzw`, 1 to 4 letters, on vectors of up to 4 lanes. A read may repeat letters and gives a scalar for one letter or a vector of that many lanes of the same lane type (3 lanes padded); a write may not repeat letters. A read lowers to a compound literal of lane reads, a write to lane stores. A swizzle counts as a field in spec 3.4's lookup, so it comes before impl methods of the same name.
6. A vector item inside a vector's brace list spreads its lanes: `(Vec4){ v.xyz, 1 }`, lowered to lane reads.
7. A cast between vectors keeps C's meaning (the bits are reinterpreted); a value conversion is a std function lowering to `__builtin_convertvector`.
8. Impls on vector types extend spec 3.8, with mangled forms `float_x4` and `float_x3`, and no `std::ops` trait impls.
9. A vector type is a valid generic type argument with its own mangled form. A bounded `T` meets `Add`, `Sub`, `Mul`, `Div` for vector type arguments through C's operators, but not `Eq` or `Ord`.
10. libclang's `CXType_Vector` and `CXType_ExtVector` map to the same kind, so a header's `__m256` is a known type.
11. Lane types: the integer types, `float`, `double`; not `bool`, pointers or `long double`. Lane counts: a power of two up to 64 bytes in total, plus 3.
12. Cove passes `-Wno-psabi` to the C compiler.

### Proposals this plan makes (open to change)

- `std::math` is a follow-up plan; this plan is the compiler only.[^std-scope]
- `_Float16` and the 128-bit integers are not lane types.[^lane-types]
- Both attributes are read only on a typedef's name; `[[vector(n)]]` on a variable or member is a parse error, and on a parameter it is ignored, like a misplaced `[[inline]]`.[^placement]
- A vector type with no typedef, such as the result of `v.xy`, is spelled inline as `typeof(float __attribute__((vector_size(2 * sizeof(float)))))`, with no generated typedefs.[^spelling]
- Two vector operands, and a vector converted to a vector, must have the same lane count; differing lane types are left to the C compiler.[^lane-count]
- A vector operand compared with a scalar broadcasts as for any operator: `v == 0` is one `bool`.
- The lane mask of 8-byte lanes is `long`, of 4-byte lanes `int`, of 2-byte `short`, of 1-byte `signed char`.[^mask-type]
- Compound assignment through a swizzle, `v.xy += w`, is allowed; `&`, `++` and `--` on a swizzle of several lanes are errors.
- An integer literal subscript past the last lane is an error, `p[3]` on a `Vec3`; a subscript computed at run time is not checked.
- A brace list whose lanes exceed the vector's is an error, `(Vec3){ 1, 2, 3, 4 }`.
- A swizzle after `?.` is an error.

### A vector is a semantic type kind of its own

`SemKind::Vector` joins the kinds in [src/sema/types.h:22](src/sema/types.h#L22). Its `SemType::base` is the lane type, an unqualified `Builtin`, and a new field `SemType::lanes` holds the lane count as written, 3 included. Types are interned by structure, so `lanes` joins the key in `TypeTable::make` ([src/sema/types.cpp:183](src/sema/types.cpp#L183)). Typedefs stay transparent: `Vec4` and a header's `__m128` are one type. `Vec3` and `Vec4` are two types, although C sees both as 4 lanes of `float`. Precedent: the built-in path every arithmetic type takes, which `plans/int128-types.md` followed, and spec 3.8's type symbols for impls ([src/sema/collect_impls.cpp:44](src/sema/collect_impls.cpp#L44)), which a vector reuses unchanged; `Param` and `Results` were added as kinds the same way.

| Written | Cove type | `describe_type` | `mangled_type` |
|---|---|---|---|
| `typedef float Vec4 [[vector(4)]];` | `Vector`, `float`, 4 | `float [[vector(4)]]` | `float_x4` |
| `typedef float Vec3 [[vector(3)]];` | `Vector`, `float`, 3 | `float [[vector(3)]]` | `float_x3` |
| `typedef unsigned char Bytes [[gnu::vector_size(16)]];` | `Vector`, `unsigned char`, 16 | `unsigned char [[vector(16)]]` | `unsigned_char_x16` |
| `const Vec4` | the above, `const` | `const float [[vector(4)]]` | `const_float_x4` |
| `immintrin.h`'s `__m128i` (libclang) | `Vector`, `long long`, 2 | `long long [[vector(2)]]` | `long_long_x2` |

### Reading the two attributes

A typedef whose declarator carries `[[vector(n)]]` or `[[gnu::vector_size(n)]]` (also spelled `gnu::__vector_size__`) declares a vector over the typedef's type. One helper in `src/sema/types.cpp`, `vector_attribute_type`, reads the attribute for both callers: `Checker::decl_type` ([src/sema/check_type.cpp:307](src/sema/check_type.cpp#L307)), which reports its problems, and the typedef branch of `named_head_type` ([src/sema/lookup.cpp:125](src/sema/lookup.cpp#L125)), which builds impl heads before type checking and returns null on a problem. `Checker::check_group` ([src/sema/check.cpp:66](src/sema/check.cpp#L66)) lowers every typedef that has one of the attributes, so an unused typedef's errors are still reported.

The argument is a decimal integer literal. The lane type must be a `Builtin` with a size in `lane_size` (below); a type the frontend cannot see makes the typedef's type unknown without an error. The lane count must be 3, or a power of two whose lanes take at most 64 bytes. `vector_size(n)` gives `n / lane_size` lanes and must divide evenly.

| Typedef | Result |
|---|---|
| `typedef float Vec4 [[vector(4)]];` | 4 lanes |
| `typedef double D8 [[vector(8)]];` | 8 lanes, 64 bytes |
| `typedef int32_t I4 [[gnu::vector_size(16)]];` | 4 lanes of `int` |
| `typedef float Five [[vector(5)]];`, `typedef double D16 [[vector(16)]];` | lane-count error |
| `typedef float V3 [[gnu::vector_size(12)]];` | lane-count error, with the hint `write [[vector(3)]]` |
| `typedef float V [[gnu::vector_size(4 * 4)]];` | literal error |
| `typedef bool B4 [[vector(4)]];`, `typedef long double L2 [[vector(2)]];`, `typedef char *P [[vector(2)]];` | lane-type error |

`lane_size` gives 1 for the three `char` types, 2 for `short` and `unsigned short`, 4 for `int`, `unsigned int` and `float`, 8 for `long`, `unsigned long`, `long long`, `unsigned long long` and `double`, and 0 for every other kind.[^lp64]

### Spelling vectors in C

A typedef keeps its attribute in the generated C. `[[vector(n)]]` is a Cove attribute (`is_cove_attribute`, [src/parse/ast.cpp:37](src/parse/ast.cpp#L37)), so `attributes_text` skips it, and `named_declarator_text` ([src/backend/c_printer.cpp:447](src/backend/c_printer.cpp#L447)) prints it as `vector_size` with the lane count rounded from 3 to 4 and the size counted by C:

| Cove | Generated C (in `cove_types.h`) |
|---|---|
| `typedef float Vec3 [[vector(3)]];` | `typedef float main__Vec3 [[gnu::vector_size(4 * sizeof(float))]];` |
| `typedef int32_t I8 [[vector(8)]];` | `typedef int32_t main__I8 [[gnu::vector_size(8 * sizeof(int32_t))]];` |
| `typedef float V8f [[gnu::vector_size(32)]];` | `typedef float main__V8f [[gnu::vector_size(32)]];` (unchanged) |

A vector type printed from its semantic type, where no typedef is at hand (swizzle results, lane masks, temporaries, generic copies, `Self`, receiver copies), is spelled by `spelled` ([src/sema/types.cpp:717](src/sema/types.cpp#L717)) as `typeof(<lane> __attribute__((vector_size(<lanes> * sizeof(<lane>)))))`, 3 lanes as 4. `c_type_spelling` counts an unqualified vector as plain, so it does not wrap that form in a second `typeof`.[^spelling]

### Operators

`Checker::binary_type` sends an operator with a vector operand, other than `&&` and `||`, to a new `vector_operator_type`, after `reject_type_parameter` and before the arithmetic cases. The result is computed on operand types without qualifiers.

| Operands (`Vec4 v, w`, `Vec3 p`) | Result type | Notes |
|---|---|---|
| `v + w`, `v - w`, `v * w`, `v / w`, `v % w`, `v & w`, `v \| w`, `v ^ w`, `v << w`, `v >> w` | `Vec4` (the left operand's type) | `%` and the bitwise operators on `float` lanes are C's errors |
| `v * 2`, `2.0f - v` | `Vec4` | the C compiler applies gcc's lossless broadcast rule |
| `v < w`, `v <= 1`, `v > w`, `v >= w` | `int [[vector(4)]]` (`TypeTable::lane_mask`) | each lane -1 or 0 |
| `v == w`, `v == 0` | `bool` | every lane equal; holds the mask in a temporary |
| `v != w` | `bool` | some lane differs; holds the mask in a temporary |
| `p + v`, `p == v` | error | lane counts differ |
| `v && w`, `!v`, `if (v)` | as today | the C compiler reports them |

`unary_type` gives `-v`, `+v` and `~v` the operand's type without qualifiers. `satisfies_intrinsically` ([src/sema/impls.cpp:194](src/sema/impls.cpp#L194)) lets a vector meet `Add`, `Sub`, `Mul` and `Div`, and not `Eq` or `Ord`, so `Instances::bound_callee` finds no impl for a vector and the copy keeps C's operator, as for a built-in type.

### Values read more than once go into statement temporaries

Five lowerings read a value several times, and each value must be evaluated once: the lane mask of `==` and `!=`, the object of a swizzle read of several lanes, the object and the value of a swizzle write, and a spread item. The checker records the type of each temporary in a new `Expr::temporary_types`, indexed by a level, and adds the expression to the statement's temporaries through `note_temporary` ([src/sema/check_expr.cpp:462](src/sema/check_expr.cpp#L462)). The backend declares each one before the statement as `[[maybe_unused]] <spelled type> cove_n<line>_<col>_<level>__;`, through `temporary_declarations` ([src/backend/c_printer.cpp:743](src/backend/c_printer.cpp#L743)). The statement wrapping, the `for` handling and the names are those of `??` and `?.` (spec 7.4).[^temporaries]

| Level | Held on | Holds |
|---|---|---|
| `VALUE_TEMPORARY` (0) | a `==` or `!=` Binary; a swizzle Member of several lanes; a swizzle write's Assign | the lane mask; the swizzle's object (its value, after auto-deref); the written value |
| `ADDRESS_TEMPORARY` (1) | a swizzle write's Assign | the address of the object written into |
| `SPREAD_TEMPORARY` (2) | a spread item of a brace list | the item's value |

An object that names a variable or parameter needs no temporary: the swizzle reads it directly (`names_variable`, [src/sema/check_impl.cpp:20](src/sema/check_impl.cpp#L20), moved out of its anonymous namespace).[^names] A one-letter swizzle never needs one: it is the C subscript `v[i]`. A temporary needs a statement, so outside a function body `hold_temporary` reports an error.

### Swizzles

`find_member` reads `.name` on a vector as a swizzle when `name` is 1 to 4 of the letters `x`, `y`, `z`, `w`, after `member_target` has counted auto-deref and before `note_null_tests`. A new `swizzle_member` checks it, sets `Expr::swizzle`, and returns `MemberLookup::Outcome::Field` with a `Field` it keeps in a new `Checker::_swizzles` (a `std::deque`, so pointers stay valid). `member_type` and `member_call_type` then treat it as any field. A name that is not swizzle-shaped goes on to the vector's impls, as for a built-in type.[^swizzle-field]

| Expression (`Vec4 v`, `Vec3 p`, `Vec8 e`, `Vec4 *ptr`) | Result |
|---|---|
| `v.x`, `ptr.w` | `float`, the lane: `v[0]`, `(*ptr)[3]` |
| `v.zyx`, `v.xxxx` | `Vec3`-shaped `float [[vector(3)]]`, `float [[vector(4)]]` |
| `p.w` | error: `p` has 3 lanes |
| `e.x` | error: more than 4 lanes, use `e[0]` |
| `ptr?.xy` | error: a swizzle follows `.` |
| `v.length()` | not swizzle-shaped: `impl Vec4`'s method |
| `v.xy()` | a field that is called: the C compiler reports it |
| `v.rgb` with no impl on `Vec4` | error: neither a swizzle nor a method |

A swizzle of several lanes is a new vector, not an lvalue: `is_lvalue` ([src/sema/check_impl.cpp:31](src/sema/check_impl.cpp#L31)) says so, so a method called on one gets a copy (`(T[1]){ … }`). `&`, `++` and `--` on one are errors.

**Writes.** `assign_type` ([src/sema/check_expr.cpp:192](src/sema/check_expr.cpp#L192)) hands an assignment whose left side is a swizzle of several lanes to a new `swizzle_write`. That function rejects a repeated letter, drops the read temporary the Member holds, and holds the written value at level 0, plus the object's address at level 1 unless the object names a variable. Compound assignment reads the lanes through the same object.

| Cove (`Vec4 v`, `Vec2 w`, `Vec4 *g()`) | Lowering (`V2` stands for the spelled 2-lane type, `T` for each temporary declaration) |
|---|---|
| `Vec2 a = v.yx;` | `main__Vec2 a = (V2){ v[1], v[0] };` |
| `Vec2 b = f().ww;` | `T t0; main__Vec2 b = (t0 = main__f(), (V2){ t0[3], t0[3] });` |
| `v.zx = w;` | `T t0; (t0 = w, v[2] = t0[0], v[0] = t0[1]);` |
| `v.xy += w;` | `T t0; (t0 = (V2){ v[0], v[1] } + (w), v[0] = t0[0], v[1] = t0[1]);` |
| `g().xy = w;` | `T t1; T t0; (t1 = &(*main__g()), t0 = w, (*t1)[0] = t0[0], (*t1)[1] = t0[1]);` |
| `u = v.zx = w;` | `T t0; u = (t0 = w, v[2] = t0[0], v[0] = t0[1], t0);` |

A write whose value is thrown away (`Expr::any_chain_value`, set by `Parser::throw_away` for every expression kind) omits the final `, t0`.[^write-value]

### Equality

`v == w` lowers to the mask and a reduction over the lanes Cove reads, joined by `&` for `==` and `|` for `!=`. A 3-lane vector reduces over three lanes, so its fourth lane, which may hold anything, even NaN, never decides the result.

| Cove | Lowering |
|---|---|
| `bool e = a == c;` with `Vec3 a, c` | `T t0; bool e = ((t0 = (a == c)), (bool)((t0[0] & t0[1] & t0[2]) != 0));` |
| `bool d = v != w;` with `Vec4 v, w` | `T t0; bool d = ((t0 = (v != w)), (bool)((t0[0] \| t0[1] \| t0[2] \| t0[3]) != 0));` |

### Spreading in brace lists

`check_initializer_list` passes a list whose target is a vector to a new `check_vector_list`. That function checks each item against the lane type. An item without designators whose type is a vector spreads: the list records the target in a new `Initializer::spread_type`, and an item that neither names a variable nor is a swizzle holds its value at level 2. A swizzle item's lanes come straight from its object, through the swizzle's own temporary when it has one. When no item has designators, the items' lanes (a spread item counts its lanes, any other item 1) may not exceed the target's.

The printer gives a spread list its lane reads in place. When an item needs a temporary, the list becomes an expression that assigns the temporaries first, since C leaves the order of a brace list's items unspecified.[^temporaries]

| Cove (`Vec3 p`, `Vec3 f()`, `Vec4 g()`) | Lowering |
|---|---|
| `Vec4 h = { p, 1 };` | `main__Vec4 h = {p[0], p[1], p[2], 1};` |
| `Vec4 q = (Vec4){ v.xy, v.zw };` | `main__Vec4 q = (main__Vec4){v[0], v[1], v[2], v[3]};` |
| `Vec4 k = (Vec4){ f(), 1 };` | `T t2; main__Vec4 k = (main__Vec4)(t2 = main__f(), (V4){t2[0], t2[1], t2[2], 1});` |
| `Vec4 s = { g().zy, 7, 8 };` | `T t0; main__Vec4 s = (t0 = main__g(), (V4){t0[2], t0[1], 7, 8});` |
| `(Vec3){ 1, 2, 3, 4 }` | error: 4 lanes for 3 |

A compound literal prints as before, `(<type>)` before the list's text, so a list that became an expression is cast to its own type, which C allows between vectors of one type.[^compound-literal-cast]

### Conversions and subscripts

`check_type_parameter_conversion` ([src/sema/check_expr.cpp:167](src/sema/check_expr.cpp#L167)), which every initializer, assignment, argument, return, destructuring and `?:` already calls, also rejects converting a vector to a vector of another lane count. `Vec4 v = p;` with `Vec3 p` is then an error, since it would let `.w` read `p`'s fourth lane.[^conversion] A cast keeps C's meaning. `index_type` ([src/sema/check_expr.cpp:638](src/sema/check_expr.cpp#L638)) gives `v[i]` the lane type and rejects an integer literal index at or past the lane count.

### Impls, generics and bounds

`allowed_type` ([src/sema/collect_impls.cpp:121](src/sema/collect_impls.cpp#L121)) accepts an unqualified vector, and a pointer to one, as it accepts an arithmetic built-in. The I2 check already rejects any `std::ops` trait on a type symbol whose type is not a `Tag` ([src/sema/collect_impls.cpp:342](src/sema/collect_impls.cpp#L342)). `find_member`'s built-in branch ([src/sema/check_expr.cpp:717](src/sema/check_expr.cpp#L717)) also serves vectors. With these, `impl Vec3 { float dot(Vec3 o) const }` gives `main__float_x3__dot`, whose `self` is `const typeof(float __attribute__((vector_size(4 * sizeof(float))))) *`. `unusable_type_argument` accepts a vector already, since its only part is a built-in, and `twice<Vec4>` becomes `main__twice__float_x4`. The mock resolver's typedef head ([src/sema/resolve.cpp:617](src/sema/resolve.cpp#L617)) uses the same typedef helper as `named_head_type`, so `T::m` through a vector typedef finds the vector's impls.

### Header vector types

`HeaderReader::convert_unqualified` maps `CXType_Vector` and `CXType_ExtVector` to `TypeTable::vector` of the converted element and `clang_getNumElements`, when `valid_vector` accepts them, else to unknown. The header cache writes each type's lane count in a new last column of its `type` lines ([src/sema/c_headers.cpp:921](src/sema/c_headers.cpp#L921), read at [src/sema/c_headers.cpp:887](src/sema/c_headers.cpp#L887)); a rebuilt `cove` never reads an old cache, since the key holds a digest of the executable.

### `-Wno-psabi` for every compile

`make_cc_command` ([src/main.cpp:310](src/main.cpp#L310)) puts `-Wno-psabi` right after `-std=c2x`, before every package and user flag, so a user's `-Wpsabi` wins. gcc warns, under `-Werror` fatally, that a 32-byte vector passed by value without AVX "changes the ABI"; one Cove build never mixes objects built with different flags. clang accepts the flag and has nothing to silence.[^psabi]

---

## Public API

### Language (spec 7.11)

```cove
typedef float Vec4 [[vector(4)]];              // lanes
typedef float V8f [[gnu::vector_size(32)]];    // bytes, as in C
v.x   v.zyx   v.zx = w;   v.xy += w;           // swizzles
(Vec4){ p, 1 }                                 // spread
v == w   v != w                                // bool
v < w                                          // lane mask
impl Vec3 { float dot(Vec3 o) const { … } }    // spec 3.8
```

### Semantic types (`src/sema/types.h`)

```cpp
enum class SemKind : uint8_t { Unknown, Builtin, Nullptr, Pointer, Array, Function, Tag, Results, Param, Vector };

struct SemType {
    // … existing fields …
    uint8_t lanes = 0;    // Vector: the lane count as written, 3 included; `base` is the lane type
};

class TypeTable {
public:
    /** A vector of `lanes` lanes of `lane`, an unqualified builtin that valid_vector accepts (spec 7.11). */
    const SemType *vector(const SemType *lane, uint8_t lanes);

    /** The lane mask `<` gives on `vector`: the signed integer vector of its lane width and count (spec 7.11). */
    const SemType *lane_mask(const SemType *vector);
};

/** True if a vector may have `lanes` lanes of `lane` (spec 7.11): a builtin lane_size knows, 3 or a power of two lanes, at most 64 bytes. */
bool valid_vector(const SemType *lane, long long lanes);

/** A typedef's vector attribute, `[[vector(n)]]` or `[[gnu::vector_size(n)]]`, or null (spec 7.11). */
const Attribute *vector_attribute(const Attributes &attrs);

/** The decimal integer literal an attribute's argument holds, or 0 if it holds something else. */
long long attribute_count(const Attribute &attr);

/**
 * The type a typedef with vector attribute `attr` declares over `lane` (spec 7.11): the vector, or unknown when the
 * frontend cannot see `lane`; null, with `problem` set to the message, when the attribute or lane type is not allowed.
 */
const SemType *vector_attribute_type(TypeTable &types, const Attribute &attr, const SemType *lane, std::string &problem);
```

### Impl heads (`src/sema/lookup.h`)

```cpp
/**
 * The type a Cove typedef declares, read in its own module as impl heads read types (impl_head_type), its vector
 * attribute applied (spec 7.11); null when it names no type an impl head can take.
 */
const SemType *typedef_head_type(const Symbol &typedef_sym, TypeTable &types);
```

### AST (`src/parse/ast.h`)

```cpp
/** The levels of Expr::temporary_types (spec 7.11). */
enum VectorTemporary : uint8_t {
    VALUE_TEMPORARY = 0,    // a `==` or `!=`'s lane mask, a swizzle's object, a swizzle write's value
    ADDRESS_TEMPORARY = 1,  // the address of the object a swizzle write stores into
    SPREAD_TEMPORARY = 2,   // a vector item of a brace list, spread into lanes
};

struct Expr {
    /** Type checking: for a Member, a swizzle of a vector's lanes (spec 7.11). */
    bool swizzle = false;

    /** Type checking: the type of each temporary a vector operation stores a value in, by VectorTemporary level; null for a level it does not use (spec 7.11). */
    std::vector<const SemType *> temporary_types;
};

struct Initializer {
    /** Type checking: for a brace list of a vector that spreads a vector item, that vector type, unqualified (spec 7.11). */
    const SemType *spread_type = nullptr;
};

/** True for a swizzle of several lanes, through parentheses: a new vector, not an lvalue (spec 7.11). */
bool reads_several_lanes(const Expr *expr);
```

### Checker (`src/sema/check_internal.h`)

```cpp
bool names_variable(const Expr *expr);    // moved out of check_impl.cpp's anonymous namespace

class Checker {
    const SemType *vector_operator_type(Expr *expr, const SemType *left, const SemType *right);
    MemberLookup swizzle_member(Expr *member, const SemType *vector);
    void swizzle_write(Expr *assign);
    void check_vector_list(Initializer &list, const SemType *target);
    void hold_temporary(Expr *expr, VectorTemporary level, const SemType *type);
    void reject_lane_group_operation(const Expr *operand, const std::string &op);

    std::deque<Field> _swizzles;    // the fields swizzle_member returns, one per swizzle checked
};
```

---

## Internal Structure

`hold_temporary` and how `swizzle_write` drops the read temporary of its Member:

```cpp
void Checker::hold_temporary(Expr *expr, VectorTemporary level, const SemType *type) {
    if (_statement == nullptr) {
        error(expr->loc, "this vector operation stores a value in a temporary, so it is allowed only in a function body (spec 7.11)");
        return;
    }

    if (expr->temporary_types.empty()) {
        note_temporary(expr);
    }

    expr->temporary_types.resize(std::max<size_t>(expr->temporary_types.size(), level + 1));
    expr->temporary_types[level] = type;
}

// in swizzle_write, before holding the write's own temporaries:
std::erase(_statement->temporaries, member);
member->temporary_types.clear();
```

The printer's lane helpers in [src/backend/c_printer.cpp](src/backend/c_printer.cpp), in its anonymous namespace:

```cpp
/** `object`, a vector expression, dereferenced `derefs` times: `v`, `(*p)`, `(**pp)`. */
std::string dereferenced(const std::string &object, int derefs);

/** Lane `lane` of `object` dereferenced `derefs` times: `v[1]`, `(*p)[1]`. */
std::string lane_text(const std::string &object, int derefs, int lane);

/** A vector expression's lanes as C element texts, and the assignment, empty if none, that must run before them. */
struct Lanes {
    std::string prefix;
    std::vector<std::string> elements;
};

/**
 * A swizzle's named lanes, through its VALUE_TEMPORARY when it has one; a spread item's lanes, through its
 * SPREAD_TEMPORARY when it has one; else a variable's lanes `v[0]` to `v[n - 1]`.
 */
Lanes vector_lanes(const Expr *expr);
```

`member_text` prints a one-letter swizzle as `lane_text(expr_text(lhs), auto_derefs, lane)`, and one of several letters as `(<spelled>){ <elements> }`, wrapped as `(<prefix>, …)` when `vector_lanes` gave a prefix. `binary_text` prints a Binary with `temporary_types` as the reduction, `expr_text`'s `Assign` case a write with `temporary_types` through `swizzle_write_text`, and `initializer_text` a list with `spread_type` as its elements, or as `(<prefixes>, (<spelled>){…})` when any item gave a prefix. `temporary_declarations` handles an expression with `temporary_types` first and continues, since a swizzle Member's `auto_derefs` would otherwise reach the `?.` loop.

---

## Ordered Implementation Steps

`make` (clang-tidy as an error gate) must pass after steps 1, 4, 6 and 8.

1. **Semantic types** in [src/sema/types.h](src/sema/types.h) and [src/sema/types.cpp](src/sema/types.cpp): `SemKind::Vector` (doc comment: "`Vector` is a vector of `lanes` lanes of `base` (spec 7.11)"); `SemType::lanes`; `lanes` in `make`'s key and in `_interned`'s tuple type; `TypeTable::vector`, `TypeTable::lane_mask`, `lane_size` (anonymous namespace), `valid_vector`, `vector_attribute`, `attribute_count`, `vector_attribute_type`, as [Public API](#public-api) declares them; a `Vector` case in `trait_types_match` (`a->lanes == b->lanes && trait_types_match(a->base, b->base, false)`) and `describe_type` (`float [[vector(4)]]`, qualifiers first); `same_type` compares `lanes` for vectors; `spelled` spells a vector as [Spelling vectors in C](#spelling-vectors-in-c) shows; `c_type_spelling` counts an unqualified vector as plain; `mangled_type` gives `part_form(base) + "_x" + lanes`, after the qualifier words. The lane-count message of `vector_attribute_type`: "a vector has 3 lanes or a power of two lanes, at most 64 bytes in all, so '<attribute as written>' on '<lane>' does not fit (spec 7.11)", plus "; write [[vector(3)]] for 3 lanes" for a `vector_size` giving 3. The literal message: "'vector' takes its lane count, and 'vector_size' its size in bytes, as a decimal integer literal (spec 7.11)". The lane-type message: "a vector's lanes are an integer type other than 'bool', 'float' or 'double', not '<type>' (spec 7.11)". Check: `make`; `grep -n 'case SemKind::Vector' src/sema/types.cpp` shows the two switches.

2. **AST and parser** in [src/parse/ast.h](src/parse/ast.h), [src/parse/ast.cpp](src/parse/ast.cpp) and [src/parse/parse_decl.cpp](src/parse/parse_decl.cpp): `VectorTemporary`, `Expr::swizzle`, `Expr::temporary_types`, `Initializer::spread_type`, `reads_several_lanes`; `"vector"` in `is_cove_attribute` and its doc comment's list; in `Parser::parse_init_declarator` ([line 348](src/parse/parse_decl.cpp#L358)), after `decl->attrs = name.attrs;`, a `[[vector(n)]]` on a declarator whose group is not a typedef calls `fatal(attr->loc, "[[vector(n)]] makes a vector type, so it belongs on a typedef: 'typedef float Vec4 [[vector(4)]];' (spec 7.11)")`. Check: `make`.

3. **Typedef lowering and impl heads**: in `Checker::decl_type`, a typedef with `vector_attribute` gets `vector_attribute_type` of its lowered type, reporting the problem at the attribute's `loc` and giving unknown; in `Checker::check_group` ([src/sema/check.cpp:66](src/sema/check.cpp#L66)), call `decl_type` for each declarator that has a vector attribute. In [src/sema/lookup.cpp](src/sema/lookup.cpp), move `named_head_type`'s typedef branch ([line 141](src/sema/lookup.cpp#L141)) into an internal `typedef_type(const Symbol &, TypeTable &, std::vector<const Symbol *> &expanding)` that keeps its guard against a typedef that contains itself and applies the vector attribute, returning null on a problem; `named_head_type` calls it, and the exported `typedef_head_type(const Symbol &typedef_sym, TypeTable &types)` (declared in [src/sema/lookup.h](src/sema/lookup.h)) calls it with an empty `expanding`, as `impl_head_type` does; [src/sema/resolve.cpp:617](src/sema/resolve.cpp#L617) calls it in place of `impl_head_type(*head->module, *head->decl->type, _types)`. `allowed_type` accepts `base->kind == SemKind::Vector` beside the arithmetic built-in. `satisfies_intrinsically` returns true for a vector and the four arithmetic traits. Check: `make`; once step 10 adds its lines, `tests/diagnostics/builtin_impls` reports I2 for `Vec4`.

4. **C headers** in [src/sema/c_headers.cpp](src/sema/c_headers.cpp): the `CXType_Vector` / `CXType_ExtVector` case in `convert_unqualified`, using `clang_getElementType` and `clang_getNumElements`; the `lanes` column in `write_type` (after the parameter indexes, and in its doc comment) and `read_type` (`SemKind::Vector` gives `_types.vector(types.at(base), lanes)`). Check: `make`, then `tests/project/test_c_header_cache.sh` passes.

5. **Temporaries, conversions, operators and subscripts** in [src/sema/check_expr.cpp](src/sema/check_expr.cpp), [src/sema/check_impl.cpp](src/sema/check_impl.cpp) and [src/sema/check_internal.h](src/sema/check_internal.h):
    - Move `names_variable` out of the anonymous namespace and declare it in `check_internal.h`. In `is_lvalue`, a Member for which `reads_several_lanes` holds is not an lvalue.
    - `hold_temporary` as [Internal Structure](#internal-structure) shows; the comment of `note_temporary` names vector operations too.
    - `check_type_parameter_conversion`: two vectors with different `lanes` report "cannot convert '<value>' to '<target>': a vector converts only to a vector of its lane count; spread it, as in '(Vec4){ v, 0 }', or swizzle it (spec 7.11)". Its doc comment says so.
    - `binary_type` and `vector_operator_type` as [Operators](#operators) gives them. Two vectors with different lane counts report "'<op>' needs vectors of one lane count, but has '<left>' and '<right>' (spec 7.11)" and give unknown; `==` and `!=` call `hold_temporary(expr, VALUE_TEMPORARY, _types.lane_mask(vector))`.
    - `unary_type`: a vector operand of `-`, `+` or `~` gives the operand without qualifiers; `&`, `++` and `--` call `reject_lane_group_operation`, and so does `operand_type` for `PostIncDec`. The message: "'<op>' needs an lvalue, but '.<letters>' reads its lanes into a new vector (spec 7.11)".
    - `index_type`: a vector `lhs` gives `lhs->base`; an `IntLiteral` index (`std::stoull(text, nullptr, 0)`) at or past `lanes` reports "lane <n> is past the last lane of '<type>', which has <lanes> (spec 7.11)" at the index.

    Check: `make`.

6. **Swizzles, writes and spreads**:
    - In `find_member`, after `member_target` and before `note_null_tests`: a vector target with operator `.` and a name of 1 to 4 `xyzw` letters returns `swizzle_member(member, target)`. `swizzle_member` reports, in this order: `?.` ("a swizzle follows '.', not '?.' (spec 7.11)"); more than 4 lanes ("swizzles read vectors of up to 4 lanes, and '<type>' has <n>; use a subscript such as 'v[0]' (spec 7.11)"); a letter at or past the lane count ("'<type>' has <n> lanes, so it has no lane '<letter>' (spec 7.11)"). Each gives `Outcome::Incomplete`. Otherwise it sets `member->swizzle`, holds the object's type without qualifiers at `VALUE_TEMPORARY` for several letters whose object does not name a variable, and returns the field: the lane type for one letter, else `_types.vector(lane, letters)`.
    - The built-in branch at [line 717](src/sema/check_expr.cpp#L717) also takes `SemKind::Vector`. In the `!is_record` branch, `.` on a vector that was not called reports "'.<name>' is neither a swizzle, written with 'x', 'y', 'z' and 'w', nor a method of '<type>' (spec 7.11)" in place of the struct-or-union message.
    - In `assign_type`, after both operands are checked, `reads_several_lanes(expr->lhs)` calls `swizzle_write(expr)`: a repeated letter reports "a swizzle that is written names each lane once, but '.<letters>' names '<letter>' twice (spec 7.11)"; otherwise drop the Member's temporaries, hold its type at `VALUE_TEMPORARY` and, unless its object names a variable, a pointer to the object's type (the Member's `lhs->sem` with `auto_derefs` levels removed, its qualifiers kept) at `ADDRESS_TEMPORARY`.
    - In [src/sema/check_compose.cpp:278](src/sema/check_compose.cpp#L278), `check_initializer_list` returns through `check_vector_list` for a vector target, as [Spreading in brace lists](#spreading-in-brace-lists) describes; the lane-count message: "this brace list gives <n> lanes, but '<type>' has <lanes> (spec 7.11)" at the list.

    Check: `make`.

7. **Backend** in [src/backend/c_printer.cpp](src/backend/c_printer.cpp): `named_declarator_text` appends `[[gnu::vector_size(<lanes, 3 as 4> * sizeof(<type_text(decl.type, "")>))]]` for a `[[vector(n)]]` (its count from `attribute_count`); `temporary_declarations` declares each non-null level of `temporary_types` as `[[maybe_unused]] ` + `active_instances().spelled_type(type)` + ` ` + `temporary_name(expr, level)` + `; `, then continues; the lane helpers of [Internal Structure](#internal-structure); `member_text` for swizzles; `binary_text` for `==` and `!=` with temporaries; `swizzle_write_text` for an `Assign` with temporaries, reached from `expr_text`; `initializer_text` for a list with `spread_type`. Every type spelled from a semantic type goes through `active_instances().spelled_type`. Lane literals of swizzles print `{ a, b }`, with spaces as receiver copies do; spread lists keep `initializer_text`'s `{a, b}`. Check: `make`; `cove emit` of the run test and `gcc -std=c2x -Wno-psabi -pedantic-errors -fsyntax-only` on its `.c` files.

8. **Driver** in [src/main.cpp](src/main.cpp): a constant `PSABI_FLAG = "-Wno-psabi"` beside `C_STANDARD_FLAG`, with a doc comment giving the reason in one sentence, and `.cflags = {C_STANDARD_FLAG, PSABI_FLAG, "-I", c_dir}` in `make_cc_command`; its doc comment mentions the flag. Check: `make`.

9. **Run test** `tests/run/vector_types/` with `main.cove`, `simd.h` and `expected.txt` as [Expected Behaviour](#expected-behaviour) gives them. Check: `make test`; the same with `CC=clang` (see [Verification](#verification)).

10. **Diagnostics and errors tests:**
    - `tests/diagnostics/vector_types/main.cove` and `expected.txt`, as [Expected Behaviour](#expected-behaviour) lists them.
    - In `tests/diagnostics/builtin_impls/main.cove`, three lines before `int main(void)`: `typedef float Vec4 [[vector(4)]];`, `impl ops::Add for Vec4 { Self add(const Self *other) const { return *self + *other; } }` and `impl Vec4 { float first() const { return (*self)[0]; } }`; `expected.txt` gains the I2 line for `'float [[vector(4)]]'` and nothing for `impl Vec4`.
    - `tests/errors/vector_placement/main.cove` holding `float v [[vector(4)]];` and `int main() { return 0; }`, and `expect` holding `belongs on a typedef`.

    Check: `make test`.

11. **Project test** `tests/project/test_vector_types.sh`, as [Verification](#verification) describes. Check: `make test`.

12. **Documents**, as [Documentation Impact](#documentation-impact) lists. Check: `make docs` (`mkdocs build --strict`) and `make test` (whole-file blocks compile).

13. **Budget**: `git diff --shortstat <base> -- src/` within the limits of the [Overview](#overview).

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `src/sema/types.h` |
| Modify | `src/sema/types.cpp` |
| Modify | `src/parse/ast.h` |
| Modify | `src/parse/ast.cpp` |
| Modify | `src/parse/parse_decl.cpp` |
| Modify | `src/sema/check.cpp` |
| Modify | `src/sema/check_type.cpp` |
| Modify | `src/sema/lookup.h` |
| Modify | `src/sema/lookup.cpp` |
| Modify | `src/sema/resolve.cpp` |
| Modify | `src/sema/collect_impls.cpp` |
| Modify | `src/sema/impls.cpp` |
| Modify | `src/sema/c_headers.cpp` |
| Modify | `src/sema/check_internal.h` |
| Modify | `src/sema/check_expr.cpp` |
| Modify | `src/sema/check_impl.cpp` |
| Modify | `src/sema/check_compose.cpp` |
| Modify | `src/backend/c_printer.cpp` |
| Modify | `src/main.cpp` |
| Create | `tests/run/vector_types/main.cove` |
| Create | `tests/run/vector_types/simd.h` |
| Create | `tests/run/vector_types/expected.txt` |
| Create | `tests/diagnostics/vector_types/main.cove` |
| Create | `tests/diagnostics/vector_types/expected.txt` |
| Modify | `tests/diagnostics/builtin_impls/main.cove` |
| Modify | `tests/diagnostics/builtin_impls/expected.txt` |
| Create | `tests/errors/vector_placement/main.cove` |
| Create | `tests/errors/vector_placement/expect` |
| Create | `tests/project/test_vector_types.sh` |
| Modify | `docs/spec.md` |
| Modify | `docs/rationale.md` |
| Modify | `docs/tour.md` |
| Modify | `docs/from-c.md` |
| Modify | `docs/build.md` |
| Modify | `README.md` |
| Modify | `CLAUDE.md` |
| Modify | `NOTES.md` |
| Modify | `ROADMAP.md` |

---

## Expected Behaviour

`tests/run/vector_types`, `tests/diagnostics/vector_types`, `tests/errors/vector_placement`, the addition to `tests/diagnostics/builtin_impls` and `tests/project/test_vector_types.sh` cover the cases below, except those marked manual.

**The run test.** `tests/run/vector_types/simd.h` (a fixture: no license header):

```c
// A C header for the vector_types test: a vector typedef in gcc's attribute form and a function over it.
#ifndef SIMD_H
#define SIMD_H

typedef float f4 __attribute__((vector_size(16)));

static inline f4 f4_scale(f4 v, float k) {
    return v * k;
}

#endif
```

`tests/run/vector_types/main.cove`:

```cove
// Vector types (spec 7.11): both typedef forms, swizzles, writes, spreads, operators, a header's vector type, impls
// and generics.
import std::ops;
import c "stdio.h";
import c "simd.h";

typedef float Vec2 [[vector(2)]];
typedef float Vec3 [[vector(3)]];
typedef float Vec4 [[vector(4)]];
typedef int IVec4 [[vector(4)]];
typedef float Vec8 [[gnu::vector_size(32)]];

impl Vec3 {
    float dot(Vec3 other) const {
        Vec3 m = *self * other;

        return m.x + m.y + m.z;
    }
}

/** Twice `a`, through ops::Add, which a vector meets with C's operator (spec 8.8). */
T twice<T: ops::Add>(T a) {
    return a + a;
}

/** A fresh vector, counting the calls, so the test sees an operand evaluated once. */
Vec4 next(int *calls) {
    ++*calls;

    return (Vec4){ 1, 2, 3, 4 };
}

/** A 32-byte vector by value, which gcc warns about without AVX unless given -Wno-psabi. */
Vec8 add8(Vec8 a, Vec8 b) {
    return a + b;
}

int main() {
    Vec4 v = { 1, 2, 3, 4 };
    Vec3 p = v.xyz;
    Vec2 yx = v.yx;
    printf("%g %g %g %g\n", p.x, p.z, yx.x, v.wwzz.y);

    v.zx = (Vec2){ 9, 8 };
    printf("%g %g\n", v.x, v.z);
    v.xy += (Vec2){ 1, 1 };
    printf("%g %g\n", v.x, v.y);

    int calls = 0;
    Vec2 ww = next(&calls).ww;
    printf("%g %d\n", ww.y, calls);

    Vec4 h = { p, 1 };
    Vec4 q = (Vec4){ next(&calls).zy, 7, 8 };
    printf("%g %g %g %d\n", h.w, q.x, q.z, calls);

    Vec3 a = { 1, 2, 3 };
    Vec3 c = a / a * a;
    printf("%d %d %d\n", a == c, a != c, v == 9);

    IVec4 m = v < (Vec4){ 5, 5, 10, 5 };
    printf("%d %d %d %d\n", m.x, m.y, m.z, m.w);

    Vec4 s = v * 2 - 1;
    printf("%g %g\n", s.x, twice<Vec4>(s).w);
    printf("%g\n", p.dot(p));

    f4 k = f4_scale((f4){ 1, 2, 3, 4 }, 0.5f);
    printf("%g %g\n", k.y, twice<f4>(k).zw.x);

    Vec8 e = { 1, 2, 3, 4, 5, 6, 7, 8 };
    printf("%g\n", add8(e, e)[7]);

    IVec4 bits = (IVec4)(Vec4){ 1, 0, 0, 0 };
    printf("%x %g\n", (unsigned)bits.x, v[2]);

    return 0;
}
```

`tests/run/vector_types/expected.txt`:

```text
1 3 2 4
8 9
9 3
4 1
1 3 7 2
1 0 0
0 -1 -1 -1
17 14
14
1 3
16
3f800000 9
```

| Line | Shows |
|---|---|
| 1 | Reads of 3 and 2 lanes, a one-letter swizzle, a repeated letter, a swizzle of a swizzle |
| 2 | A write in another order, `v.zx = …` |
| 3 | A compound write, `v.xy += …` |
| 4 | A swizzle of a call result calls once (`calls` is 1) |
| 5 | Spreading a variable, and a swizzle of a call inside a compound literal, again called once |
| 6 | `==` on `Vec3` ignores the fourth lane, which is NaN (0/0) in `c`; `!=`; a scalar broadcast in `==` |
| 7 | `<` gives the `int` lane mask, -1 or 0, assignable to `IVec4` |
| 8 | Broadcast in `*` and `-`; a generic copy `main__twice__float_x4` with `ops::Add` met through C's `+` |
| 9 | An impl on `Vec3`, `main__float_x3__dot`, called on a variable |
| 10 | A header's `f4` is `float [[vector(4)]]`: swizzles work on it, and `twice<f4>` is the same copy as `twice<Vec4>` |
| 11 | A 32-byte vector by value compiles under `-Werror` (`-Wno-psabi`), and a subscript of a call |
| 12 | A cast reinterprets bits (`1.0f` is `0x3f800000`); a subscript reads a lane |

The generated C compiles with `tests/run.sh`'s `STRICT_C` flags under gcc 13 (`make test`) and clang 18 (manual, `CC=clang`).

**The diagnostics test.** `tests/diagnostics/vector_types/main.cove` holds one line per error below, in this order, and `expected.txt` the messages `cove emit` prints for them (with `file:line:col:`), which the implementer checks against this table:

| Source line | Message |
|---|---|
| `typedef float Five [[vector(5)]];` | a vector has 3 lanes or a power of two lanes, at most 64 bytes in all, so 'vector(5)' on 'float' does not fit (spec 7.11) |
| `typedef bool Flags [[vector(4)]];` | a vector's lanes are an integer type other than 'bool', 'float' or 'double', not 'bool' (spec 7.11) |
| `typedef float Twelve [[gnu::vector_size(12)]];` | the lane-count message for 'gnu::vector_size(12)', ending "; write [[vector(3)]] for 3 lanes" |
| `typedef float Sum [[gnu::vector_size(4 * 4)]];` | 'vector' takes its lane count, and 'vector_size' its size in bytes, as a decimal integer literal (spec 7.11) |
| `static bool SAME = K == K;` (file scope, `static Vec4 K = { 1, 2, 3, 4 };` before it) | this vector operation stores a value in a temporary, so it is allowed only in a function body (spec 7.11) |
| `float w = p.w;` (`Vec3 p`) | 'float [[vector(3)]]' has 3 lanes, so it has no lane 'w' (spec 7.11) |
| `float x = e.x;` (`Vec8 e`, `typedef float Vec8 [[vector(8)]];`) | swizzles read vectors of up to 4 lanes, and 'float [[vector(8)]]' has 8; use a subscript such as 'v[0]' (spec 7.11) |
| `Vec2 n = ptr?.xy;` (`Vec4 *ptr`) | a swizzle follows '.', not '?.' (spec 7.11) |
| `Vec3 c = v.rgb;` | '.rgb' is neither a swizzle, written with 'x', 'y', 'z' and 'w', nor a method of 'float [[vector(4)]]' (spec 7.11) |
| `v.xx = (Vec2){ 1, 2 };` | a swizzle that is written names each lane once, but '.xx' names 'x' twice (spec 7.11) |
| `v.xy++;` | '++' needs an lvalue, but '.xy' reads its lanes into a new vector (spec 7.11) |
| `Vec4 s = p + v;` | '+' needs vectors of one lane count, but has 'float [[vector(3)]]' and 'float [[vector(4)]]' (spec 7.11) |
| `Vec4 t = p;` | cannot convert 'float [[vector(3)]]' to 'float [[vector(4)]]': a vector converts only to a vector of its lane count; spread it, as in '(Vec4){ v, 0 }', or swizzle it (spec 7.11) |
| `float l = p[3];` | lane 3 is past the last lane of 'float [[vector(3)]]', which has 3 (spec 7.11) |
| `Vec3 q = (Vec3){ 1, 2, 3, 4 };` | this brace list gives 4 lanes, but 'float [[vector(3)]]' has 3 (spec 7.11) |
| `Vec4 r = same<Vec4>(v);` (`T same<T: ops::Eq>(T a)`) | the existing B2 error: 'float [[vector(4)]]' does not satisfy 'Eq' |

**The errors test.** `float v [[vector(4)]];` at file scope fails with "[[vector(n)]] makes a vector type, so it belongs on a typedef: 'typedef float Vec4 [[vector(4)]];' (spec 7.11)".

**Generated C** of the run test (the project test checks the first five; spacing as the printer prints it):

| Cove | C |
|---|---|
| `typedef float Vec3 [[vector(3)]];` | `typedef float main__Vec3 [[gnu::vector_size(4 * sizeof(float))]];` in `cove_types.h` |
| `typedef float Vec8 [[gnu::vector_size(32)]];` | `typedef float main__Vec8 [[gnu::vector_size(32)]];` in `cove_types.h` |
| `v.yx` | `(typeof(float __attribute__((vector_size(2 * sizeof(float)))))){ v[1], v[0] }` |
| `p.dot(p)` | `main__float_x3__dot(&p, p)` |
| `twice<Vec4>(s)`, `twice<f4>(k)` | `main__twice__float_x4(s)`, `main__twice__float_x4(k)`; no `main__twice__float(` anywhere |
| `a == c` | `((cove_n<l>_<c>_0__ = (a == c)), (bool)((cove_n<l>_<c>_0__[0] & cove_n<l>_<c>_0__[1] & cove_n<l>_<c>_0__[2]) != 0))` |

**Manual.** A header vector type declared with clang's `ext_vector_type` (gcc does not accept it, so no test compiles one) maps to the same kind: with clang as `CC`, a header `typedef float cf3 __attribute__((ext_vector_type(3)));` gives `cf3` the type `float [[vector(3)]]`. At `-O2`, gcc compiles `v.zyxw` on a variable to one `shufps`, as the research's probe found.

---

## Verification

- `make` (clang-tidy, ASan and UBSan) builds with no diagnostic.
- `make test` passes, including `run/vector_types`, `diagnostics/vector_types`, `diagnostics/builtin_impls`, `errors/vector_placement` and `project/test_vector_types.sh`, and every existing test.
- With clang: `CC=clang build/debug_checked/cove run tests/run/vector_types/main.cove` with `tests/run.sh`'s `STRICT_C` flags (each as `--cflag`) prints `expected.txt`.
- `tests/project/test_vector_types.sh` (license header, `source "$(dirname "$0")/lib.sh"`, modelled on `tests/project/test_builtin_impls.sh`) copies the run test's `main.cove` and `simd.h` into `source/`, removes `source/net`, runs `prints "$(cat "$run/expected.txt")" "$COVE" run`, and checks with `grep -qF` the first five rows of the Generated C table in `build/debug/c/main.c` and `build/debug/c/cove_types.h`, and with `! grep -qF 'main__twice__float('` that no copy takes a `float`.
- `make docs` passes with `--strict`.
- `git diff --shortstat <base> -- src/` stays within 540 insertions and 500 lines of net growth.

---

## Documentation Impact

- **`docs/spec.md`:**
    - New section **7.11 Vector types**, after 7.10 and before `## 8. Generics`, with the rules of [Addendum: Spec 7.11](#addendum-spec-711).
    - 7.1's table: a row "`==` and `!=` on two vectors give one `bool` (7.11) | GNU C that uses a vector `==` as a lane mask must write `(a <= b) & (a >= b)`".
    - 7.4: after the `??` and `?.` bullet, one sentence: "Vector operations store values read more than once in temporaries declared the same way, with the vector's spelled type in place of `typeof_unqual` (7.11)."
    - 3.4 step 1: "until `expr` has struct type `T`" becomes "until `expr` has struct or vector type `T`"; step 2: "If `T` has a field named `m`, or `T` is a vector and `m` a swizzle (7.11), it is a field access".
    - 3.8 allowed types: add "a vector type (7.11), or a pointer to one"; the I2 bullet: "an impl of a `std::ops` trait is an error, since C defines the operators of arithmetic, vector and pointer types"; symbol names: "`dot` in `impl Vec3` is `main__float_x3__dot`".
    - 4.1 rule 2: "The result must be a struct, union or vector type"; rule 3: "a vector's members are its swizzles (7.11) and its impls' methods".
    - 8.3's table: `Vec4` and `__m128` among the accepted type arguments.
    - 8.5's names: "a vector its lane type's form, `_x` and its lane count, `float_x4`, `float_x3`", a table row `max<Vec4>` → `box__max__float_x4`; the spelling table gains the row `Vec4` → `typeof(float __attribute__((vector_size(4 * sizeof(float))))) x;` and `const typeof(…) x;`.
    - 8.8's built-in types: "vector types satisfy `Add`, `Sub`, `Mul` and `Div` as C defines their operators, lane by lane, and neither `Eq` nor `Ord`, since their `==` gives one `bool` (7.11)".
- **`docs/rationale.md`:** a section `## Vector types` after `## 128-bit integers` and before `## Generics`, with [Addendum: Rationale section](#addendum-rationale-section). Its `// vectors.cove` block is a whole file `make test` compiles.
- **`docs/tour.md`:** in section 7's list, before the "Calling Cove from C" bullet, a bullet "**Vector types:**" of two sentences and a fragment (no path line):

    ```cove
    typedef float Vec2 [[vector(2)]];
    typedef float Vec3 [[vector(3)]];
    typedef float Vec4 [[vector(4)]];

    Vec4 v = { 1, 2, 3, 4 };
    Vec3 p = v.xyz;              // a swizzle: 1, 2, 3
    v.zx = (Vec2){ 9, 8 };       // writes v.z and v.x
    Vec4 h = { p, 1 };           // a spread: 1, 2, 3, 1
    Vec4 s = v * 2 + h;          // lane by lane; the 2 applies to each lane
    bool same = h == v;          // one bool: every lane equal
    ```

    The sentences: vectors are the C compiler's SIMD types, which a header's `__m128` already is, with methods through `impl Vec3` as for `int`; a 3-lane vector takes 16 bytes, so packed data stays `float[3]`; rules in [spec 7.11](spec.md#711-vector-types).
- **`docs/from-c.md`:**
    - "C that Cove rejects": a row `typedef float v4 __attribute__((vector_size(16)));` | `typedef float v4 [[gnu::vector_size(16)]];`, or `typedef float Vec4 [[vector(4)]];` | [spec 7.11](spec.md#711-vector-types); and a row: a vector `a == b` used as a lane mask | `(a <= b) & (a >= b)`; `==` gives one `bool` | [spec 7.11](spec.md#711-vector-types).
    - "C patterns and their Cove form", rows after the 128-bit integers row: `struct { float x, y, z; }` with `vec3_add(a, b)`, or cglm's `glm_vec3_add(a, b, dest)` | `typedef float Vec3 [[vector(3)]];` and `a + b` | [Vector types](rationale.md#vector-types); `__builtin_shufflevector(v, v, 2, 1, 0, 3)` or `_mm_shuffle_ps` | `v.zyxw` | [Vector types](rationale.md#vector-types); `_mm_movemask_ps(_mm_cmpeq_ps(a, b)) == 0xF` | `a == b` | [Vector types](rationale.md#vector-types).
    - "Adopting Cove file by file" ([line 37](docs/from-c.md#L37)): after "use `-std=c2x` with gcc 13 or clang 18", add "and `-Wno-psabi` if it passes vectors of 32 bytes or more by value without AVX".
- **`docs/build.md`:** `-Wno-psabi` after `-std=c2x` in both compile commands ([line 215](docs/build.md#L215), [line 223](docs/build.md#L223)); after line 219, one sentence: "`-Wno-psabi` silences gcc's warning that a vector of 32 bytes or more passed by value without AVX changes the ABI, which matters only between objects built with different flags, which one build does not mix (spec 7.11); a `--cflag -Wpsabi` comes later and wins."; in the header-cache list ([line 246](docs/build.md#L246)), "the flags given to libclang, which are the C compiler's: `-Wno-psabi`, every `-I` …".
- **`README.md`:** after the 128-bit integers bullet: "- Vector types: `typedef float Vec4 [[vector(4)]];` gives SIMD vectors with C's operators, `v.xyz` swizzles, `(Vec4){ v.xyz, 1 }` and one `bool` from `==`, lowered to the C compiler's vector extension ([why](docs/rationale.md#vector-types))."
- **Not changed:** `docs/std/`, since std does not change; `research/`, kept as written.
- **`CLAUDE.md`:**
    - Architecture item 2, after the `[[inline]]` sentence: "`[[vector(n)]]` on a declarator that is not a typedef's is a parse error (`Parser::parse_init_declarator`, spec 7.11)."
    - Item 3: the parenthesis "(an unqualified arithmetic built-in, or an unqualified pointer whose final pointee is a built-in, `void` or a struct)" becomes "(an unqualified arithmetic built-in or vector type (spec 7.11), or an unqualified pointer whose final pointee is one of those, `void` or a struct; a Cove typedef's vector attribute applies through `typedef_head_type` in `src/sema/lookup.cpp`)".
    - Item 4, a sentence at its end: "Vector types (spec 7.11): `SemKind::Vector`, its lane type in `SemType::base` and its count in `SemType::lanes`, made by `TypeTable::vector` from a typedef's `[[vector(n)]]` or `[[gnu::vector_size(n)]]` (`vector_attribute_type` in `src/sema/types.cpp`, applied in `decl_type` and, for an unused typedef, `check_group`) or from a header; `binary_type` sends an operator with a vector operand to `vector_operator_type` (lane counts must agree; `==` and `!=` give `bool`, ordering comparisons the lane mask `TypeTable::lane_mask`); `find_member` reads a swizzle as a field (`swizzle_member`, `Expr::swizzle`, the fields in `Checker::_swizzles`) before impl methods; `assign_type` hands a write of several lanes to `swizzle_write`; `check_vector_list` spreads a vector item of a vector brace list (`Initializer::spread_type`); `hold_temporary` records each value read more than once in `Expr::temporary_types` by `VectorTemporary` level and notes it as `??`'s are; `check_type_parameter_conversion` also rejects converting between vectors of different lane counts."
    - Item 5, a sentence after the `??` and `?.` lowering: "A vector type prints as `typeof(<lane> __attribute__((vector_size(<n> * sizeof(<lane>)))))`, 3 lanes as 4 (`spelled`), and a typedef's `[[vector(n)]]` as `[[gnu::vector_size(<n> * sizeof(<lane>))]]` (`named_declarator_text`); a swizzle prints as a compound literal of lane reads, a write as lane stores, a spread list as lane reads in place, and `==` and `!=` as a reduction of the mask (`vector_lanes`, `swizzle_write_text` in `src/backend/c_printer.cpp`), each temporary declared with its spelled type (`temporary_declarations`)."
    - Item 6, after the `anonymous_c_tag` sentence: "libclang's `CXType_Vector` and `CXType_ExtVector` map to `SemKind::Vector` when `valid_vector` accepts them (`convert_unqualified`), and the cache's `type` lines carry the lane count."
    - Item 7, after the `asserts` parenthesis: "`make_cc_command` passes `-Wno-psabi` after `-std=c2x` (spec 7.11)."
    - Known gaps: drop "vector types such as `immintrin.h`'s `__m256`" from the list of C types the frontend does not model, and replace the sentence from "`[[gnu::vector_size(n)]]` on a Cove typedef reaches the C compiler" to "only the C23 attribute form declares one." with: "Vector types: `[[gnu::vector_size(n)]]` anywhere but on a typedef's name (a variable, member or parameter) reaches the C compiler while the frontend sees the lane type, and `[[vector(n)]]` on a parameter is ignored, like a misplaced `[[inline]]`; `__attribute__((vector_size(n)))` is not Cove syntax; both attributes on one typedef reach the C compiler; a header's vector of a lane type or lane count Cove does not take (`_Float16`, `bool`, more than 64 bytes) has unknown type; gcc's lossless broadcast rule, `&&`, `||`, `!` and conditions on vectors, `%` and the bitwise operators on `float` lanes, `&v.x` and `&v[i]` (clang rejects them, gcc accepts) and two vectors of one lane count but different lane types are left to the C compiler; a subscript computed at run time is not checked, so `v[i]` can read a 3-lane vector's fourth lane, whose value is unspecified; the lane sizes assume LP64; a vector operation that needs a temporary (`==`, `!=`, a swizzle of several lanes of an object that is not a variable, a swizzle write, a spread of an item that is neither a variable nor a swizzle) is an error outside a function body, and inside `sizeof`, `typeof` or `_Generic` it assigns in an operand that is not evaluated, as `??` does; a compound literal whose brace list spreads an item held in a temporary prints as a cast of a comma expression, which is not an lvalue, so `&` or a method call on it is reported by the C compiler; Cove's lane mask of 8-byte lanes is `long` and of 1-byte lanes `signed char`, while clang's own are `long long` and `char`, which convert to each other in C."
    - Decisions already made, a bullet after the 128-bit integers bullet: "Vector types (spec 7.11, user decisions, 2026-11-26): the frontend reads `[[gnu::vector_size(bytes)]]` on a typedef, and Cove's `[[vector(lanes)]]` prints as it, 3 lanes as 4; a 3-lane vector is 4 lanes in C (16 bytes for `float`), its fourth lane read by no swizzle, literal subscript or comparison, and packed storage stays `float[3]` or a struct; `==` and `!=` give one `bool`, the ordering comparisons C's lane mask, the signed integer vector of the lane width and count; scalars broadcast by gcc's rule; swizzles of `xyzw` only, 1 to 4 letters on vectors of up to 4 lanes, reads may repeat letters, writes may not, lowered to lane reads and stores, and counted as fields before impl methods; a vector item of a vector brace list spreads; casts keep C's meaning, and a value conversion is a std function over `__builtin_convertvector`; impls on vectors extend spec 3.8 (`float_x4`, `float_x3`), with no `std::ops` impls; vectors are type arguments, meeting `Add`, `Sub`, `Mul`, `Div` and not `Eq`, `Ord`; libclang's vector kinds map to the same kind; lane types are the integer types, `float` and `double`, lane counts a power of two up to 64 bytes, and 3; Cove passes `-Wno-psabi`; matrices are a later plan. Plan choices, not the user's and open to change: `std::math` is a follow-up plan; `_Float16` and the 128-bit integers are not lane types; both attributes only on a typedef, `[[vector(n)]]` elsewhere a parse error; vector types without a typedef spelled `typeof(<lane> __attribute__((vector_size(…))))`, with no generated typedefs; lane counts must agree for operands and conversions, lane types are left to C; a scalar compared with `==` broadcasts; lane masks `signed char`, `short`, `int`, `long`; values read more than once held in statement temporaries, as for `??`, and an object that is a variable read directly; compound assignment through a swizzle allowed, `&`, `++`, `--` on several lanes rejected; literal subscripts and brace lists checked against the lane count; no swizzle after `?.`."
- **`NOTES.md`** line 7: after "impls on built-in and pointer types," add "vector types with swizzles,".
- **`ROADMAP.md`** line 187: "with built-in vector types, then matrix types and `std::math`" becomes "with built-in vector types (spec 7.11, `plans/implemented/vector-types.md`), then `std::math` over them and matrix types".

---

## Potential Challenges

- **A swizzle Member's `auto_derefs` reaches the `?.` loop of `temporary_declarations`.** The vector branch comes first and continues; step 7 says so.
- **`check_group` lowers every vector typedef, `decl_type` memoizes it,** so its error is reported once even when the typedef is used many times.
- **The parenthesized write `(v.xy) = w`** must go through `swizzle_write` too, or the name shortcut would print an assignment to a compound literal, which C accepts and which writes nothing: `reads_several_lanes` strips parentheses, in the checker and in the printer.
- **Lane literal style differs from `initializer_text`'s.** Swizzle literals print `{ a, b }` and spread lists `{a, b}`; the project test's strings follow the printer, as `test_builtin_impls.sh` adjusted its own.
- **`names_variable` is false for a C header's variable or macro,** whose name could expand to a call, so its swizzles hold a temporary.
- **The diagnostics test's order** follows the checker: file-scope declarations first, typedefs in source order, then `main`'s body.
- **Inserting `SemKind::Vector` last** keeps the numbers the header cache writes for the other kinds; the cache key changes anyway with the executable.

---

## Critical Files

- [src/sema/types.h:22](src/sema/types.h#L22) and [src/sema/types.cpp](src/sema/types.cpp) — `SemKind`, `SemType`, `TypeTable::make` (179), `describe_type` (542), `same_type` (627), `spelled` (706), `mangled_type` (740), `c_type_spelling` (769).
- [src/sema/check_expr.cpp](src/sema/check_expr.cpp) — `check_type_parameter_conversion` (167), `assign_type` (192), `unary_type` (322), `binary_type` (377), `note_temporary` (462), `coalesce_type` (510, the precedent for a temporary), `index_type` (638), `find_member` (683).
- [src/backend/c_printer.cpp](src/backend/c_printer.cpp) — `temporary_name` (120), `member_text` (148), `coalesce_text` (344, the precedent for a lowering through a temporary), `named_declarator_text` (447), `expr_text` (687), `temporary_declarations` (743), `initializer_text` (763).
- [src/sema/check_compose.cpp:278](src/sema/check_compose.cpp#L278) — `check_initializer_list`.
- [src/sema/lookup.cpp:125](src/sema/lookup.cpp#L125) — `named_head_type`, and [src/sema/collect_impls.cpp:121](src/sema/collect_impls.cpp#L121) — `allowed_type`, `type_symbol` (44).
- [src/sema/c_headers.cpp:394](src/sema/c_headers.cpp#L394) — `convert_unqualified`; `read_type` (886) and `write_type` (920).
- [plans/implemented/builtin-impls.md](plans/implemented/builtin-impls.md) and [plans/int128-types.md](plans/int128-types.md) — the sibling plans.
- [docs/spec.md](docs/spec.md) 3.4, 3.8, 4.1, 7.1, 7.4, 8.3, 8.5, 8.8; [research/vector-types.md](research/vector-types.md) sections 2 and 4.1.
- [tests/run/builtin_impls/](tests/run/builtin_impls/), [tests/diagnostics/builtin_impls/](tests/diagnostics/builtin_impls/) and [tests/project/test_builtin_impls.sh](tests/project/test_builtin_impls.sh) — the tests the new ones mirror.

---

## Non-Goals

- **`std::math`** and everything it would hold: the `Vec2`, `Vec3`, `Vec4`, `IVec2` to `IVec4` and `UVec4` typedefs; `any`, `all` and `select` over lane masks, honouring a 3-lane mask's three lanes; `dot`, `cross`, `length`, `normalize`, `min`, `max`, `abs`, `clamp`, `lerp`; the value conversion of decision 7, `convert<To, From>(v)` over `__builtin_convertvector`; packed loads and stores between `float[3]` or a struct and `Vec3`; horizontal sums and shuffles for wider SIMD vectors. A follow-up plan, written against the language this plan fixes.[^std-scope]
- **Matrix types:** a later plan, likely a struct of column vectors.
- **`rgba` and other swizzle letter sets, `.lo`, `.hi`, index swizzles:** decision 5.
- **`_Float16`, `__int128`, `bool`, pointer and `long double` lanes.**[^lane-types]
- **Vector `?:` and lane-wise `&&` and `||`:** C has none, and `select` belongs to `std::math`.
- **Run-time subscript checks:** like arrays, a subscript past the end is the program's error.
- **Vector `==` as a lane mask:** written `(a <= b) & (a >= b)` until `std::math` names it.
- **CPU-feature dispatch, gathers and scatters, scalable vectors:** out of scope in the research (section 4.3).

---

## Addendum: Spec 7.11

Section 7.11, **Vector types**, states these rules, in this order. Code fences are `cove` fragments (no `// path` line) except the lowering block, which is `text`.

A vector type holds a fixed number of lanes of one arithmetic type and has C's operators lane by lane, as the GCC and Clang vector extension defines them; the C compiler lowers them to SSE, AVX or NEON as its flags allow.

```cove
typedef float Vec3 [[vector(3)]];
typedef float Vec4 [[vector(4)]];
typedef float V8f [[gnu::vector_size(32)]];    // C's form: 32 bytes, 8 lanes
```

- **Declaring.** `[[vector(n)]]` after a typedef's name declares a vector of `n` lanes of the typedef's type, and `[[gnu::vector_size(n)]]` one of `n` bytes, as in C. Each takes a decimal integer literal. `[[vector(n)]]` anywhere else is an error. A C header's vector types, such as `immintrin.h`'s `__m128` and `__m256i`, are vector types too.
- **Lanes.** The lane type is an integer type other than `bool`, also through a typedef such as `int32_t`, or `float` or `double`. The lane count is 3, or a power of two whose lanes take at most 64 bytes. The Reading-the-attributes table of this plan, as examples.
- **Three lanes.** A 3-lane vector is stored as 4 lanes: a `Vec3` takes 16 bytes and is aligned to 16. Nothing in Cove reads the fourth lane: no swizzle, no literal subscript, no comparison. Keep packed points in a `float[3]` or a struct, and spread them into a vector to compute.
- **Types.** Two vector types are the same when their lane types and counts agree; typedefs are transparent, so `Vec4` and `__m128` are one type, while `Vec3` and `Vec4` are two. Messages write a vector type `float [[vector(4)]]`.
- **Operators.** The Operators table of this plan, without its Notes column, and: the two operands must have the same lane count, and the result has the left one's type; for a lane mask of equality, write `(a <= b) & (a >= b)`.
- **Conversions.** A vector converts implicitly only to a vector of the same lane count: `Vec4 v = p;` with `Vec3 p` is an error. A cast keeps C's meaning and reinterprets the bits: `(IVec4)v` gives the bit patterns of `v`'s floats.
- **Subscripts.** `v[i]` is one lane, as in C. An integer literal at or past the lane count is an error, so `p[3]` on a `Vec3` is.
- **Swizzles.** On a vector of up to 4 lanes, `.` followed by 1 to 4 of the letters `x`, `y`, `z` and `w`, lanes 0 to 3, names lanes:

    | `Vec4 v`, `Vec2 w` | Meaning |
    | --- | --- |
    | `v.x` | lane 0, an lvalue of the lane type: `v.x = 1`, `v.y++` |
    | `v.zyx`, `v.xxyy` | a new vector of that many lanes of the lane type; letters may repeat |
    | `v.zx = w` | stores `w`'s lanes into lanes 2 and 0; letters may not repeat |
    | `v.xy += w` | `v.xy = v.xy + w`, with `v` evaluated once |

    A swizzle of several lanes is a value, so `&`, `++` and `--` on it are errors. A letter past the lane count (`p.w` on a `Vec3`), a swizzle of a vector of more than 4 lanes (use subscripts) and a swizzle after `?.` are errors. A swizzle counts as a field in member lookup (3.4): it comes before a method of the same name. Its object is evaluated once.
- **Brace lists.** A vector item without a designator in a vector's brace list gives all its lanes: `(Vec4){ p, 1 }`, `Vec4 h = { v.xy, v.zw };`. The items may not give more lanes than the vector has: `(Vec3){ 1, 2, 3, 4 }` is an error. Missing lanes are zero, as in C.
- **Impls, generics, bounds.** A vector type takes impls as a built-in type does (3.8): `dot` in `impl Vec3` is `main__float_x3__dot`. It may be a type argument (8.3), with the mangled form `float_x4` (8.5). It satisfies `Add`, `Sub`, `Mul` and `Div` through C's operators, and not `Eq` or `Ord` (8.8).
- **Lowering.** A typedef keeps its attribute, `[[vector(3)]]` printed `[[gnu::vector_size(4 * sizeof(float))]]`; a vector type without a typedef is spelled `typeof(float __attribute__((vector_size(2 * sizeof(float)))))`. Then the two lowering tables of this plan (swizzles and writes, equality, spreads) as one `text` block, with `V2` and `V4` standing for the spelled types and `T t0;` for each temporary declaration, `[[maybe_unused]] <spelled type> cove_n<line>_<col>_<level>__;`, placed before the statement as in 7.4: level 0 for a mask, a swizzle's object or a written value, 1 for the address written into, 2 for a spread item. Why each form is C23-equivalent to its Cove meaning: each value read more than once is evaluated once, by the assignment to its temporary, which has the value's own type, so no conversion happens; the comma operator sequences that assignment before the reads; a brace list's items are evaluated in an unspecified order (C23 6.7.10), so a temporary is assigned before the list, in a comma expression, never inside it; an operand that names a variable is read directly, since reading it again has no effect. A vector operation that needs a temporary is allowed only in a function body. The generated C passes `-Wno-psabi`: gcc otherwise warns that a vector of 32 bytes or more passed by value without AVX changes the ABI, which matters only between objects built with different flags.

## Addendum: Rationale section

`## Vector types`, in the shape of the other sections:

> `typedef float Vec4 [[vector(4)]];` declares a SIMD vector with C's operators lane by lane, swizzles and a `bool` from `==`. Rules: [spec 7.11](spec.md#711-vector-types).

```cove
// vectors.cove
typedef float Vec3 [[vector(3)]];
typedef float Vec4 [[vector(4)]];

impl Vec3 {
    float dot(Vec3 other) const {
        Vec3 m = *self * other;

        return m.x + m.y + m.z;
    }
}

Vec4 point(Vec3 p) {
    return (Vec4){ p, 1 };
}

bool same_xy(Vec4 a, Vec4 b) {
    return a.xy == b.xy;
}
```

```c
// generated C, abridged; V2 is typeof(float __attribute__((vector_size(2 * sizeof(float)))))
typedef float vectors__Vec3 [[gnu::vector_size(4 * sizeof(float))]];    // in the shared types header
typedef float vectors__Vec4 [[gnu::vector_size(4 * sizeof(float))]];
float vectors__float_x3__dot(const typeof(float __attribute__((vector_size(4 * sizeof(float))))) *self, vectors__Vec3 other) {
    vectors__Vec3 m = *self * other;
    return m[0] + m[1] + m[2];
}
vectors__Vec4 vectors__point(vectors__Vec3 p) {
    return (vectors__Vec4){p[0], p[1], p[2], 1};
}
bool vectors__same_xy(vectors__Vec4 a, vectors__Vec4 b) {
    { [[maybe_unused]] typeof(int __attribute__((vector_size(2 * sizeof(int))))) t;
      return ((t = ((V2){ a[0], a[1] } == (V2){ b[0], b[1] })), (bool)((t[0] & t[1]) != 0)); }
}
```

The prose after the pair (in the document, not a code fence):

- **Why.** Game math wants `a + b` on 2, 3 and 4 lanes and SIMD code wants it on 16 or 32; gcc and clang already compile their `vector_size` extension to SSE, AVX or NEON, so Cove types it rather than wrapping a library. A swizzle as a compound literal of lane reads compiles to the same single shuffle as `__builtin_shufflevector`, with no power-of-two limit (research section 2.2). `==` gives one `bool` because `if (pos == target)` is what game code means, while the ordering comparisons keep SIMD's masks. A 3-lane vector takes 16 bytes because a register holds 4 lanes, and packed storage measured no slower (research section 2.3).
- **Cost.** None at run time beyond C's: the operators are the C compiler's. A value a lowering reads more than once costs a local the compiler keeps in a register. `==` costs a reduction over the mask.
- **Not chosen.** A type syntax such as `float[<3>]` or built-in names such as `float3`: new grammar, and names do not scale to SIMD widths. `rgba` swizzles: two spellings of one thing. `==` as C's mask: `if (a == b)` would not compile. A statement expression `({ … })` for values read twice: not C23, as for `??`. A generated typedef per vector type without one: a registry like the struct instances' for something `typeof` already spells.

## Addendum: Size estimate

| File | Code | Total | Content |
|---|---|---|---|
| `src/sema/types.h`, `types.cpp` | 68 | 110 | kind, `lanes`, key, `vector`, `lane_mask`, `lane_size`, `valid_vector`, attribute reading and its three messages, describe, same, trait match, spelling, mangling |
| `src/parse/ast.h`, `ast.cpp`, `parse_decl.cpp` | 10 | 24 | levels, `swizzle`, `temporary_types`, `spread_type`, `reads_several_lanes`, `vector` attribute, placement error |
| `src/sema/lookup.h`, `lookup.cpp`, `resolve.cpp`, `collect_impls.cpp`, `impls.cpp` | 9 | 16 | `typedef_head_type`, allowed vectors, arithmetic traits |
| `src/sema/c_headers.cpp` | 9 | 12 | libclang kinds, cache column |
| `src/sema/check_internal.h`, `check.cpp`, `check_type.cpp`, `check_impl.cpp` | 19 | 41 | declarations, `_swizzles`, typedef lowering, unused typedefs, `names_variable`, `is_lvalue` |
| `src/sema/check_expr.cpp` | 88 | 135 | `hold_temporary`, conversion, operators, unary checks, subscripts, swizzles, writes |
| `src/sema/check_compose.cpp` | 20 | 30 | `check_vector_list` |
| `src/backend/c_printer.cpp` | 75 | 112 | typedef attribute, temporaries, lane helpers, swizzle reads, equality, writes, spread lists |
| `src/main.cpp` | 2 | 5 | `-Wno-psabi` |
| **Total** | **~300** | **~485** | |

## Implementation Notes

- **Budget raised to the measured size (user decision, 2026-11-26).** Written as the plan describes, with the conventions' doc comments, the change took 732 insertions and 681 lines of net growth in `src/` (`git diff --shortstat 8cd0038 -- src/`), past the hard limits of 540 and 500: about 450 code lines against the estimate's 300, the rest doc comments and blank lines. The overrun is spread over the plan's own functions and messages (`check_expr.cpp` 200 insertions against 135, `c_printer.cpp` 165 against 112, `types.h` and `types.cpp` about 178 against 110), not over added features, and no simplification short of dropping a feature closed it. The user raised the limits to the measured size, as for builtin-impls on 2026-11-21, with small growth from audit fixes accepted when it comes from simplifying.
- **Two small shared helpers the plan does not list.** `stored_lanes()` in `src/sema/types.h` (3 lanes stored as 4) serves `spelled` and the printer's typedef attribute, and `SWIZZLE_LETTERS` in `src/parse/ast.h` serves the checker's swizzle shape and lane checks and the printer's lane indexes, so each rule has one definition.
- **`names_variable` checks the expression kind.** It was called only on Name expressions; it is now called on any swizzle object and spread item, so it returns false for any other kind rather than reading a NamePath that is unused there.
- **A qualified lane type qualifies the vector.** `typedef const float CV [[vector(4)]];` gives `const float [[vector(4)]]`, as C gives a const vector, rather than a lane-type error; the lane stays an unqualified builtin, as `SemType::base` requires.
- **`vector_size` that gives 3 lanes is rejected by its own test.** `valid_vector` accepts 3 lanes, which `[[vector(3)]]` and clang's `ext_vector_type(3)` need, so `vector_attribute_type` rejects a `vector_size` whose bytes give 3 lanes separately: C's byte sizes are powers of two, and the diagnostics table asks for the lane-count error with the `[[vector(3)]]` hint.
- **Spec 7.11's lowering block names its operands apart.** The plan's two tables use `a` both as a `Vec2` declared by a swizzle and as a `Vec3` compared with `==`, and `w` both as a `Vec2` and a `Vec4`; the spec's single block declares `Vec4 v, x`, `Vec2 u, w` and names the first swizzle result `y`.
- **Blank lines before two list items in spec 7.11.** `mkdocs build --strict` (the hook in `tools/mkdocs/hooks.py`) wants a blank line before a list item that follows an indented table or paragraph, so the Conversions and Brace lists bullets have one, as 3.8's do.
- **Audit round 1: a write may not reach through a swizzle of several lanes.** Such a swizzle lowers to a compound literal, which C treats as an lvalue, so `v.xy.x = 7`, `v.xyz[1] = 8`, `v.zyx.xy = w`, `++v.xy.x` and `&v.xy.x` compiled and changed only the literal. The invariant: no assignment, `&`, `++`, `--` or receiver taken by address reaches the storage of a swizzle of several lanes, directly or through one-letter swizzles, further swizzles and subscripts. `lane_group_of` in `src/parse/ast.cpp`, replacing the plan's `reads_several_lanes`, walks those links and returns the swizzle; its readers are `reject_lane_group_operation` (assignments, `&`, prefix and postfix `++` and `--`), `assign_type`, which writes through the outermost swizzle only when the walk from its object finds none, and `is_lvalue`, which copies a receiver that names such lanes. A subscript reaches a group only through a swizzle, whose result is a vector, so the walk needs no type. `tests/diagnostics/vector_types` adds the first three writes.
- **Audit round 1: compound assignment checks lane counts.** `v += p` with `Vec4 v` and `Vec3 p` passed and added `p`'s hidden fourth lane, while `v = v + p` was an error. The invariant: every operator on two vectors, compound assignment included, needs one lane count. `assign_type` passes a compound assignment on a vector to `vector_operator_type`, whose only effect for an arithmetic operator is that check; `tests/diagnostics/vector_types` adds `v += p`.
- **Audit round 1: the address and spread temporaries and a used write value are tested.** The run test adds `same(&v, &calls).xy = …`, `same(&v, &calls).zw += …`, `Vec2 u = v.wz = …` and `(Vec4){ three(&calls), 1 }`, with a call counter that shows each object evaluated once. Test-only.
- **Audit round 2: destructuring targets keep the same invariant.** `check_destructuring_assignment` assigned each target without the walk, so `v.xy.x, v.zw = f();` compiled and stored only into compound literals. It now calls `reject_lane_group_operation` on each target, so a target that is a swizzle of several lanes or reaches into one is an error, which spec 6.3 and 7.11 now say; lowering `v.zw` as a target into lane stores would take more code for a form no test or user asked for. A plan choice, open to change. `tests/diagnostics/vector_types` adds the line.
- **Size after the audit.** The fixes add 25 insertions and 26 lines of net growth to `src/` (757 and 707 against `8cd0038`; deletions fell from 51 to 50), past the raised limits of 732 and 681 by about 3.5%.
- **Post-audit fixes (user request, 2026-11-26).** The audit's advisories, fixed after it: a vector's lane, a one-letter swizzle or a subscript of a vector, has no address in `is_lvalue` (clang rejects `&v[1]`), so a method called on one gets a copy, as for any receiver that is not an lvalue; a swizzle object or spread item that names a `volatile` variable goes in its temporary, so it is read once, while writes into a volatile vector's lanes, one store per lane, are a known gap in CLAUDE.md; `check_type_parameter_conversion` strips matching pointer levels before its lane-count test, so `Vec4 *q = &p;` with `Vec3 p` is an error; `[[vector(0)]]` gets the lane-count message (`attribute_count` gives -1 for a non-literal); a swizzle after `->` is reported like one after `?.`; the impl-head error names vector types; the `impls.cpp` comment, long lines and spec 7.11's wording are fixed, the docs list `__m128` in its import wherever they name it as a vector, and `tests/diagnostics/vector_types` adds `[[vector(0)]]`, `++v.xy.x`, `&v.xy.x`, `Vec4 *wide = &p;` and `ptr->xy`, the run test a method on a lane and a volatile swizzle and spread. `src/` is now 781 insertions and 52 deletions against `8cd0038`, net 729; most of the growth is rewrapped lines and the pointer loop.

---

## Notes

[^std-scope]: The brief offered `std::math` as part of this plan or a follow-up and leaned toward the smallest compiler change. Every decided language feature works without it: masks print and assign, `==` gives a `bool`, and swizzles and spreads replace most shuffles. A `std::math` written now would fix names (`Vec3` vs a user's own), the 3-lane rule for reductions, and the generic form of `convert<To, From>` before this plan's types exist to test them, and it brings its own documentation page, `nav` entry and behaviour tests in `tests/std`. Its follow-up plan holds the list in Non-Goals; the value conversion of decision 7 is the one item whose lowering is already decided, `__builtin_convertvector(v, To)` inside a generic, passing `T` as a type argument of a C builtin.

[^lane-types]: Decision 11 allows `_Float16` "only if cheap". Cove has no `BuiltinKind` for it, so it would need a lexer keyword, a specifier weight, a rank and a libclang mapping, as `plans/int128-types.md` spends for `__int128`, for a type no std module uses yet; a header's `_Float16` vectors stay unknown. The 128-bit integers of that plan are integer types, but `lane_size` gives them 0: gcc accepts `__int128` lanes, but nothing asks for them, and admitting them would need a 16-byte lane mask type.

[^placement]: The decision names typedefs. Accepting the attributes on variables, members and parameters too would need the attribute applied at three more lowering sites (`collect_fields` lowers members with `lower_type`, not `decl_type`, and `param_type` lowers parameters) and printed in `params_text`, where attributes come before the type and might apply to the parameter rather than the type. `parse_init_declarator` sees every declarator but a parameter, so one check there covers variables and members; a parameter's misplaced `[[vector(n)]]` joins the existing gap for misplaced Cove attributes.

[^spelling]: Probed on 2026-11-26 with gcc 13.3 and clang 18.1, `-std=c2x` and `tests/run.sh`'s `STRICT_C` flags. `typeof(float __attribute__((vector_size(2 * sizeof(float)))))` passes in both, as a declaration's type, a parameter's, a compound literal's (`(typeof(…)){ v[0], v[1] }`), an array of one for a receiver copy (`(typeof(…)[1]){ x }`) and under `typeof(typeof(…) *)`, and it is the same type as a `[[gnu::vector_size(8)]]` typedef. The C23 form inside a type name, `typeof(float [[gnu::vector_size(8)]])`, is rejected by clang ("'vector_size' attribute ignored"). `sizeof` counts the bytes in C, so the frontend never prints a size it computed, and a typedef's lane type prints as written (`sizeof(int32_t)`). Generated typedefs, one per vector type that has none, were rejected: they need a registry and an ordering in `cove_types.h` like the struct instances', and a new one changes `cove_types.h` and recompiles every module.

[^lane-count]: Comparing whole types would reject C that compiles: `__m128i` is `long long [[vector(2)]]`, while the mask of two `double` lanes is `long [[vector(2)]]` to Cove, and C converts either to the other (probed in both compilers). A lane-count difference is the one mismatch C accepts silently that breaks Cove's rules, since a `Vec3` and a `Vec4` are one C type; differing lane types of one count, such as `float` and `int`, C rejects itself.

[^mask-type]: gcc gives a comparison of `double` lanes a mask of `long` lanes and clang one of `long long`; for `char` lanes gcc gives `signed char` and clang `char`. Both compilers convert either form to the other implicitly (probed: `L2 m = x < y;` and `LL2 m = x < y;` both compile in both). Cove's choice only names the type in messages and mangled forms, and spells temporaries; `long` matches `int64_t` on glibc.

[^lp64]: The frontend needs lane sizes only to count the lanes of `vector_size(n)` and to apply the 64-byte limit. Cove and std target 64-bit platforms (user decision, 2026-11-26), whose C ABIs on Linux and macOS are LP64; a target where `long` is 4 bytes would count `long` lanes wrong, which the C compiler would then report.

[^temporaries]: The precedent is `??` and `?.` (spec 7.4, `coalesce_text` and `temporary_declarations` in `src/backend/c_printer.cpp`), which already solve "evaluate once, read twice" with temporaries declared before the statement, and whose statement wrapping, `for` handling and naming carry over unchanged. `docs/rationale.md:213` records that statement expressions `({ … })` were rejected for `??` as not C23, so they are not used here either, though they would print locally. The temporaries' type is the spelled vector type rather than `typeof_unqual(<value>)`: the frontend knows every vector type exactly, and printing an operand twice would put a swizzle's own assignment inside `typeof`, which clang warns about. C23 6.7.10 leaves the evaluation order of a brace list's items unspecified, so a temporary assigned inside one item and read in another could be read first; the assignment therefore goes in a comma expression before the whole list.

[^names]: Without the shortcut, `v.yx` would print as `(t0 = v, (V2){ t0[1], t0[0] })` with a temporary before the statement, and `(Vec4){ p, 1 }` the same. Reading a variable twice has no effect, so the common forms print as the research's probes wrote them, and as fast; the shortcut costs one `names_variable` test per site. A C header's variable may be a macro that expands to a call, so it is not a variable for this purpose.

[^swizzle-field]: `MemberLookup::Outcome::Field` carries a `const Field *`, which `member_type`, `member_call_type` and `report_arrow_promotion` read. A field owned by the checker, one per swizzle checked, lets a swizzle reach all three unchanged; a new outcome would need a case at each of them.

[^write-value]: Probed: `(t0 = w, v[2] = t0[0], v[0] = t0[1], t0);` as a statement fails `-Wunused-value` under `-Werror` in both gcc and clang. `Parser::throw_away` already marks every thrown-away expression, of any kind, with `any_chain_value`.

[^compound-literal-cast]: Probed in both compilers: `(Vec4)(t = make(), (V4){ t[2], t[1], 1, 2 })` and the same comma expression as a designated member's initializer compile and give the right lanes. The cast's result is not an lvalue, unlike a compound literal, so `&` or a method call on such a literal is reported by the C compiler; a variable or a swizzle item, the common spreads, keep the literal as it is.

[^conversion]: The function's name speaks of type parameters, but it is the one check every conversion site already calls (ten call sites in `src/sema`), so the vector rule joins it with a doc comment that says so. Renaming it would touch every call site and CLAUDE.md for no change in behaviour.

[^psabi]: Research section 2.1: gcc 13 warns "AVX vector return without AVX enabled changes the ABI" (`-Wpsabi`, on by default) for a 32-byte vector passed or returned by value, also in a `static inline` function at `-O0`, which `-Werror` makes fatal; probed again on 2026-11-26 with the run test's `add8`. clang 18 accepts `-Wno-psabi` with `-Werror` and never warns. Adding the flag to every compile, not only to programs with vectors, keeps the commands the same for every build.
