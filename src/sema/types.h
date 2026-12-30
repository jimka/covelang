// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "parse/ast.h"
#include "sema/symbols.h"

namespace cove {

/**
 * `Param` is a type parameter of the enclosing generic declaration, opaque inside its body (spec 8.4). `Vector` is a
 * vector of `lanes` lanes of `base` (spec 7.11). `Matrix` is `lanes` columns of the vector `base` (spec 7.17).
 */
enum class SemKind : uint8_t {
    Unknown, Builtin, Nullptr, Pointer, Array, Function, Tag, Results, Param, Vector, Matrix
};

/** The fewest and the most columns, and rows, a matrix has: GLSL's mat2 to mat4 (spec 7.17). */
constexpr long long MIN_MATRIX_COUNT = 2;
constexpr long long MAX_MATRIX_COUNT = 4;

struct TagInfo;
struct Context;

/** A semantic type, with typedefs resolved. Owned by TypeTable. */
struct SemType {
    SemKind kind = SemKind::Unknown;
    uint8_t quals = 0;                       // QUAL_* bits from ast.h; an array's are its element's (C23 6.7.4.1)
    BuiltinKind builtin = BuiltinKind::Int;  // Builtin
    const SemType *base = nullptr;           // Pointer: pointee; Array: element; Function: return type
    std::vector<const SemType *> params;     // Function, after parameter adjustment
    bool variadic = false;                   // Function
    TagInfo *tag = nullptr;                  // Tag
    std::vector<const SemType *> results;    // Results: the element types (spec 6.2)
    const TypeParam *param = nullptr;        // Param
    uint8_t lanes = 0;                       // Vector: the lane count as written, 3 included; `base` is the lane type
                                             // Matrix: the column count, `base` the column vector
    bool ext = false;                        // Vector: a C header declares it with clang's `ext_vector_type`, which
                                             // `!`, `&&`, `||` and `?:` take lane by lane (spec 7.11)
    uint32_t bits = 0;                       // Builtin BitInt and UnsignedBitInt: the N of `_BitInt(N)` (C23 6.2.5)
    std::string spelling;                    // Unknown: the C type a declaration gives, as libclang spells it, or empty
    bool scalar = false;                     // Unknown with a spelling: libclang reads it as a scalar type (C23 6.2.5)

    /** Unknown: why Cove cannot tell the type, a clause after "Cove cannot tell …: "; empty after an error (spec 2.4). */
    std::string reason;

    /** Unknown with a reason: one a warning already gave, which a later use does not warn about again (spec 2.4). */
    bool reported = false;
    std::optional<uint64_t> length;          // Array: its element count, where Cove computes it; none for `[]`
    bool untold_length = false;              // Array: a length Cove does not compute, unlike `[]`: written or completed

    // Set by TypeTable::make from the fields above.
    const SemType *unqualified = nullptr;  // the type without top-level qualifiers, itself where it has none
    const SemType *plain = nullptr;        // `unqualified` with no part `ext`, which C counts as the same type
    uint32_t nesting = 0;                  // levels of pointers, function types and instances (nests_too_deep)
    bool c_tag = false;                    // it is or holds, at any depth, a tag no Cove module defines
    bool declared_tag = false;             // … a tag a C file declares but does not define (TagInfo::c_declared_only)
};

/** True for a type the frontend cannot see into: null or the unknown type. */
inline bool is_unknown(const SemType *type) {
    return type == nullptr || type->kind == SemKind::Unknown;
}

/** True for the character types, `char`, `signed char` and `unsigned char` (C23 6.2.5). */
inline bool is_character(const SemType *type) {
    BuiltinKind kind = type->builtin;
    bool character = kind == BuiltinKind::Char || kind == BuiltinKind::SignedChar || kind == BuiltinKind::UnsignedChar;

    return type->kind == SemKind::Builtin && character;
}

/** True for C's `_Float16`, a real number whose type Cove does not model otherwise. */
inline bool is_half(const SemType *type) {
    return type->kind == SemKind::Unknown && type->spelling == "_Float16";
}

/** Where a C header declares something, as libclang's expansion location gives it; no file for none. */
struct CPlace {
    std::string file;
    unsigned line = 0;
    unsigned col = 0;
    TextRange doc{};  // the doc comment of the member or tag declared there (doc_comment); a 0 line for none
};

/** A named member of a struct or union. */
struct Field {
    std::string name;
    const SemType *type = nullptr;
    bool is_composed = false;  // declared with `compose` (spec 5.1)
    Loc loc{};                 // where a Cove struct declares it, for cove check --index; no file for a C member
    CPlace c_place{};          // where a header declares a C member, for cove check --index; empty for a Cove one
    CPlace c_type_place{};     // a C member's type's declaration, as CName::type_place
    TagInfo *anonymous = nullptr;  // the C11 anonymous member it was flattened from, the outermost one; else null
    bool is_macro = false;  // a C member an object-like macro replaces, at the macro's place (Checker::macro_member)
    bool bit_field = false;
};

enum class FieldsState : uint8_t { NotBuilt, Building, Built };

/**
 * A struct, union or enum: one per Cove tag, per instance's arguments and per C definition, and one per C tag that a C
 * file only declares. Pointer identity is type identity within the checks of one module, which read every type in
 * that module's view (Checker::view): there a tag another module's C file only declares is the module's definition.
 */
struct TagInfo {
    TagKind kind = TagKind::Struct;

    /**
     * How messages name it: `struct tm`, `div_t` if named by a typedef, an instance's `struct Pair<int, long>`, which
     * is spelled on first use, as its spelling may double with each level of nesting (spec 8.5).
     */
    const std::string &name() const;

    mutable std::string own_name;      // name()'s text: given when the tag is made, an instance's empty until name()
    const TagDecl *def = nullptr;      // the Cove definition with a body; null for C tags and unknown members
    FieldsState fields_state = FieldsState::NotBuilt;
    std::vector<Field> fields;         // own fields, C11 anonymous members flattened; see Checker::fields_of
    const Symbol *sym = nullptr;       // the module-level tag symbol, or a C struct's ImplTable::c_structs symbol
                                       // once an impl names it; else null
    const SemType *type = nullptr;     // the tag's type, made on first use; one Cove cannot tell for a record clang
                                       // declares itself that CLANG_RECORDS lacks (HeaderReader::register_tag)
    std::vector<const SemType *> type_args;  // an instance of a generic struct: its arguments; `sym` is the generic's
    CPlace c_place;                    // where a header defines a C tag, else declares it; empty otherwise
    bool c_declared_only = false;      // a C tag a module's C file declares but does not define (spec 2.4)
    bool transparent = false;          // a C union whose definition clang keeps `transparent_union` on (spec 7.1)
    bool size_zero = false;            // a C tag whose definition has size 0 (Checker::has_size_zero)
    std::string c_layout;              // a C tag's definition as the first C file to read it does (add_layout)
    std::unordered_map<const Context *, std::string> c_other_layouts;  // as each C file does that reads it otherwise
    std::vector<CPlace> c_definitions; // for such a tag: each definition of its kind and name the program reads
    std::string c_spelling;            // how C spells a tag it cannot name by a tag: `main__Pair`, or
                                       // `struct main__NodePtr` for one a pointer typedef names; a record clang
                                       // declares itself as an array's element, x86-64's `struct __va_list_tag`,
                                       // through clang's typedef; or an unnamed macro type's for questions

    /**
     * An enum: its underlying type (spec 7.4), fixed or libclang's, an unqualified integer builtin; where Cove cannot
     * tell it, an unknown type with the reason, or the silent unknown after an error or while it is decided.
     */
    const SemType *underlying = nullptr;
};

/** Type arguments in place of type parameters (spec 8.5). */
using Substitution = std::unordered_map<const TypeParam *, const SemType *>;

/** The substitution binding each of `params` to the argument at its position. */
Substitution bind_type_params(const std::vector<TypeParam> &params, const std::vector<const SemType *> &args);

/** A copy's type arguments in place of `function`'s parameters: its impl's first, then its own (spec 8.6). */
Substitution bind_function_type_args(const Symbol &function, const std::vector<const SemType *> &args);

/** `trait`'s `Self` bound to `self` and its type parameters to `args` (spec 3.3, 8.7). */
Substitution bind_trait_params(const TraitDecl &trait, const SemType *self, const std::vector<const SemType *> &args);

/** Owns every semantic type of the program. */
class TypeTable {
public:
    /**
     * An unknown type: with a `spelling`, the unqualified C type a C declaration gives that Cove does not model,
     * `_Float16`, a `scalar` one when libclang reads it so, whose reason says so; without, the silent unknown, which an
     * error that Cove or the C compiler reports leaves (spec 2.4).
     */
    const SemType *unknown(const std::string &spelling = "", bool scalar = false);

    /** An unknown type Cove cannot tell, for `reason`, a clause after "Cove cannot tell …: " (spec 2.4). */
    const SemType *untold(const std::string &reason);

    /** The underlying type of the enum `name`, as a message spells it, whose values no integer type of clang holds. */
    const SemType *too_large_enum(const std::string &name);

    /** `type`, an unknown type with a reason, as one whose warning was given (SemType::reported); any other as it is. */
    const SemType *reported(const SemType *type);

    /** An unqualified builtin type. */
    const SemType *builtin(BuiltinKind kind);

    /** The type of `nullptr`. */
    const SemType *nullptr_type();

    /** `_BitInt(bits)`, or `unsigned _BitInt(bits)` when `is_unsigned` (C23 6.2.5). */
    const SemType *bit_int(bool is_unsigned, uint32_t bits);

    /** `type` with `quals` added; `type` itself if there is nothing to add. */
    const SemType *with_quals(const SemType *type, uint8_t quals);

    /** `type` without any top-level qualifiers. */
    static const SemType *without_quals(const SemType *type) { return type->unqualified; }

    /** `type` as a type argument: of two types C counts as one, always the same (SemType::plain). */
    const SemType *type_argument(const SemType *type) { return with_quals(type->plain, type->quals); }

    const SemType *pointer_to(const SemType *pointee);
    /** An array of `element`, of `length` elements where it is known, else `untold` (SemType::untold_length). */
    const SemType *array_of(const SemType *element, std::optional<uint64_t> length = std::nullopt, bool untold = false);
    const SemType *function(const SemType *result, std::vector<const SemType *> params, bool variadic);
    const SemType *tag_type(TagInfo &tag);

    /** While set, called by tag_type first for an enum with a Cove definition, from Checker::open_enums on. */
    std::function<void(TagInfo &)> decide_enum;

    /** The result of a function with a return type list: one type per value (spec 6.2). */
    const SemType *results(std::vector<const SemType *> elements);

    /** A vector of `lanes` lanes of `lane`, an unqualified builtin that valid_vector accepts; `ext` as SemType::ext. */
    const SemType *vector(const SemType *lane, uint8_t lanes, bool ext = false);

    /** A matrix of `columns` columns of the vector `column`, whose lanes are a `float` or `double` (spec 7.17). */
    const SemType *matrix(const SemType *column, uint8_t columns);

    /** The lane mask `<` gives on `vector`: the signed integer vector of its lane width, count and `ext` (spec 7.11). */
    const SemType *lane_mask(const SemType *vector);

    /** The tag a module-level tag symbol declares. */
    TagInfo &tag_for_symbol(const Symbol &sym);

    /** The tag a block-scope or anonymous tag definition declares. */
    TagInfo &tag_for_definition(const TagDecl &def);

    /**
     * A tag no Cove module declares, shared by kind and name; its members are those its header defines, else unknown.
     */
    TagInfo &c_tag(TagKind kind, const std::string &name);

    /** A new C tag with no name of its own, as in `typedef struct { … } div_t;`, named `typedef_name` if not empty. */
    TagInfo &anonymous_c_tag(TagKind kind, const std::string &typedef_name);

    /** A new C tag of a definition other than the first of its kind and name, which `c_tag` does not share. */
    TagInfo &distinct_c_tag(TagKind kind, const std::string &name);

    /** A new C tag that a C file declares and does not define (TagInfo::c_declared_only), not shared by name. */
    TagInfo &declared_c_tag(TagKind kind, const std::string &name);

    /** The tag `c_tag` made for `kind` and `name`, or null. Before type checking only the header reader makes them. */
    TagInfo *find_c_tag(TagKind kind, const std::string &name) const;

    /** Every tag made so far, Cove's and the headers'. */
    std::deque<TagInfo> &tags() { return _tags; }

    /**
     * `field`, a member no tag holds (a swizzle's or a member macro's), kept as long as the table, so that
     * MemberDetails::field still points to it when cove check --index reads it after type checking.
     */
    const Field *keep_field(Field field) { return &_fields.emplace_back(std::move(field)); }

    /** Make `sym` the symbol of the C tag `tag`, which `tag_for_symbol(sym)` then returns (spec 3.7). */
    void attach_symbol(TagInfo &tag, const Symbol &sym);

    /** The type of the type parameter `param`, opaque in the body of its generic declaration. */
    const SemType *type_param(const TypeParam &param);

    /** The instance of the generic struct `generic` for `args`: one tag per list of arguments (spec 8.5). */
    TagInfo &instance_tag(const Symbol &generic, std::vector<const SemType *> args);

    /** `type` with each of its direct parts (type_parts) replaced by what `part` gives for it. */
    const SemType *with_parts(const SemType *type, const std::function<const SemType *(const SemType *)> &part);

    /** `type` with each parameter in `substitution` replaced by its argument; instances are made for new arguments. */
    const SemType *substitute(const SemType *type, const Substitution &substitution);

    /** Each of `types` with `substitution` put in. */
    std::vector<const SemType *> substitute_all(const std::vector<const SemType *> &types,
                                                const Substitution &substitution);

    /** An instance's fields, built once from the generic's; null while the generic's own fields are not built. */
    const std::vector<Field> *instance_fields(TagInfo &instance);

    /** Array to pointer to its element, function to pointer to itself, anything else unchanged. */
    const SemType *decayed(const SemType *type);

    /**
     * Integer promotion: small integers become `int`, an enum its underlying type's promotion, which is unknown where
     * Cove cannot tell it; other arithmetic types stay; an unknown type is returned as it is; the rest is unknown.
     */
    const SemType *promoted(const SemType *type);

    /**
     * The usual arithmetic conversions; an unknown operand, or an enum's unknown underlying type, as it is, the left
     * first; unknown if either side is not arithmetic.
     */
    const SemType *common_arithmetic(const SemType *a, const SemType *b);

private:
    /** Hashes and compares types by the fields that tell them apart, which make's derived ones do not. */
    struct Structure {
        size_t operator()(const SemType *type) const;
        bool operator()(const SemType *a, const SemType *b) const;
    };

    const SemType *make(SemType type);

    /** The pointer or array type (`kind`) over `base`, an array's length as array_of's. */
    const SemType *derived(SemKind kind, const SemType *base, std::optional<uint64_t> length, bool untold);
    TagInfo &make_tag(TagKind kind, const std::string &name, const TagDecl *def);

    std::deque<SemType> _types;
    std::deque<TagInfo> _tags;
    std::deque<Field> _fields;  // keep_field's, in place
    const SemType *_nullptr = nullptr;
    std::unordered_map<BuiltinKind, const SemType *> _builtins;
    std::unordered_set<const SemType *, Structure, Structure> _interned;  // each of `_types`
    const SemType *_silent = make({});  // the unknown type an error leaves; after what `make` fills
    std::map<std::pair<const Symbol *, std::vector<const SemType *>>, TagInfo *> _instances;
    std::unordered_map<const Symbol *, TagInfo *> _symbol_tags;
    std::unordered_map<const TagDecl *, TagInfo *> _definition_tags;
    std::map<std::pair<TagKind, std::string>, TagInfo *> _c_tags;
};

/**
 * The C every generated translation unit starts with, through `cove_types.h` (spec 7.4): the 128-bit integer typedefs,
 * each matrix's struct, and the macros that choose a product's form (spec 7.10, 7.17).
 */
const std::string &c_prelude();

/** Which structs, unions and enums an instance's spelling gives their module path, by their symbol (describe_type). */
using WithModule = std::function<bool(const Symbol &)>;

/**
 * How a type is shown in diagnostics: `int`, `const char *`, `char[]`, `int (void)`, `struct Node`, an unknown type's
 * spelling, `_Float16`, or `<unknown>`; with `with_module`, as the editor index shows it: an instance's generic and
 * each struct, union or enum in its arguments that a module declares and `with_module` takes get that module's path,
 * `struct Box<struct geo::P>`, `struct geo::Wrap<int>`.
 */
std::string describe_type(const SemType *type, const WithModule &with_module = {});

/** `text` without its leading `struct `, `union ` or `enum `. */
std::string without_keyword(const std::string &text);

/**
 * The most levels of pointers, function types and instances a type argument may nest. A generic that calls itself
 * with a growing argument (`grow<T *>` inside `grow<T>`) would print copies for ever; this ends it after 32 copies.
 * It is far beyond a type written by hand (`char ****` is 5 levels, `List<List<Pair<int, int>>>` is 3).
 */
constexpr size_t MAX_TYPE_ARGUMENT_DEPTH = 32;

/** True if `type` nests more than MAX_TYPE_ARGUMENT_DEPTH levels, too deep for a type argument (spec 8.5). */
bool nests_too_deep(const SemType *type);

/** Spec 8.5's error for a generic whose copies or instances would nest too deep, at the generic. */
std::string endless_instantiation(const Symbol &generic);

/** A copy of a generic function or an instance of a generic struct, as a walk meets it: its generic and arguments. */
struct GenericCopy {
    const Symbol *generic = nullptr;
    std::vector<const SemType *> args;
};

/**
 * A step of a walk's chain made again: from `args`, arguments of the generic of the chain's copy `i`, the arguments
 * of the copy that the use or member leading from copy `i` to copy `i + 1` makes from them; none when it makes no
 * copy of copy `i + 1`'s generic.
 */
using RepeatStep =
    std::function<std::optional<std::vector<const SemType *>>(size_t, const std::vector<const SemType *> &)>;

/**
 * The generic spec 8.5's error names for `chain`, a walk's copies from its root to the first too deep, whose steps
 * `step` makes again: of the generics that recur without end through a stretch of the chain to their last copy on it,
 * the one whose last copy is nearest the end, else the last copy's own (spec 8.5).
 */
const Symbol *endless_generic_of(TypeTable &types, const std::vector<GenericCopy> &chain, const RepeatStep &step);

/** The types `type` is made of: an instance's arguments, a list's results or a function's parameters, then any base. */
std::vector<const SemType *> type_parts(const SemType *type);

/** True if `type` holds a type parameter anywhere. */
bool holds_param(const SemType *type);

/** True if `type` holds the type parameter `param` anywhere. */
bool holds(const SemType *type, const TypeParam &param);

bool is_void(const SemType *type);
bool is_bit_field(const Expr *expr);      // a bit-field itself, not its value, as `+f.a` is
bool is_pointer(const SemType *type);
bool is_integer(const SemType *type);     // integer builtins including bool, char and `_BitInt(N)`, and enums
bool is_arithmetic(const SemType *type);  // is_integer, plus the real and complex floating types
bool is_complex(const SemType *type);     // `float _Complex`, `double _Complex`, `long double _Complex`
bool is_bit_int(const SemType *type);     // `_BitInt(N)` and `unsigned _BitInt(N)`
bool is_record(const SemType *type);      // struct or union
bool is_struct(const SemType *type);      // a struct, an instance of a generic one included; false for null
bool is_callable(const SemType *type);    // a function or a pointer to one

/** A C struct or union with no definition: one a C file only declares, or one nothing declares (spec 2.4). */
bool undefined_c_tag(const TagInfo &tag);

/**
 * True if `.name` on `type` reads a field, which comes before any method (spec 3.4): an own field of a struct or union
 * whose fields are built (Checker::fields_of), or a swizzle of a vector, whatever its lane count (spec 7.11).
 */
bool reads_field(const SemType *type, const std::string &name);

/**
 * The struct a `compose` field of type `type` promotes from: an unqualified struct with a definition, in Cove or in a
 * C header; else null.
 */
TagInfo *composable_struct(const SemType *type);

/**
 * The integer type a value of `type` computes as (C23 6.7.3.3): an enum's underlying type, an unknown type where Cove
 * cannot tell it; any other type itself.
 */
const SemType *integer_type_of(const SemType *type);

/**
 * True if `a` and `b` are one type apart from their top-level qualifiers: one interned type, or two that differ only in
 * a tag that one C file declares and another defines (C23 6.2.7, spec 2.4). An unknown type equals nothing.
 */
bool same_type(const SemType *a, const SemType *b);

/** The element type `T` of std::slice's `Slice<T>`, with any qualifiers; null for any other type (spec 7.14). */
const SemType *slice_element(const SemType *type);

/** True for std::string's `Str` with any qualifiers: the struct a string literal converts to (spec 7.7). */
bool is_std_str(const SemType *type);

/** One of std's types whose `[i]` is a call of its `at` or `at_mut` (spec 7.14), and how its subscripts work. */
struct StdSubscripts {
    std::string_view module;
    std::string_view name;
    bool owns;    // it owns its elements, which its own `const` makes const: `[i]` calls `at_mut` on one not const
    bool parts;   // its elements lie side by side, so it has `[a:b]`
    bool inside;  // its elements may be in the object itself, so their addresses are addresses in the object
};

/** The row of `type`, with any qualifiers; null for a type without std's subscripts, and for null. */
const StdSubscripts *std_subscripts(const SemType *type);

/**
 * True if `element` is the element type `from` with qualifiers added or none, `_Atomic` the same in both, as C23
 * 6.5.17.2 converts pointers: an atomic type is no qualified version of its type (C23 6.2.5) and may differ in size.
 */
bool adds_qualifiers(const SemType *from, const SemType *element);

/** How two types compare under C's compatibility (C23 6.2.7); Unknown when Cove cannot tell. The least wins. */
enum class Compatibility : uint8_t { No, Unknown, Yes };

/**
 * Whether `a` and `b` are compatible, as `?:` compares them (C23 6.2.7, 6.5.16): the same type,
 * qualifiers included at every level; an enum and its underlying type; arrays and pointers by their elements, arrays
 * of two known lengths only of one; functions by their results, parameters without their top-level qualifiers and
 * `...`. Unknown for an unknown type without a spelling, or an enum whose underlying type Cove cannot tell; two
 * spelled unknown types are compatible exactly when they are one type.
 */
Compatibility compatible(const SemType *a, const SemType *b);

/**
 * Whether `a` and `b` are one C type, as clang's GNU cast to a union compares a member's with the operand's: compatible
 * without its enum and array-length allowances; Unknown where Cove cannot tell a part, an uncomputed length included.
 */
Compatibility same_c_type(const SemType *a, const SemType *b);

/**
 * True if `impl`, a function type or a return type list, matches `trait`, whose `Self` is already substituted (spec
 * 3.3, 6.2): compatible, but an enum only with itself; an unknown matches anything.
 */
bool matches_trait_type(const SemType *trait, const SemType *impl);

/**
 * True if a value of type `value` has the type of an `[[exact]]` parameter of type `param` (spec 7.13): one type apart
 * from qualifiers at any level and functions' parameters, which the C compiler checks; arrays of unknown length match.
 */
bool matches_exactly(const SemType *value, const SemType *param);

/**
 * True if a vector may have `lanes` lanes of `lane` (spec 7.11): a lane lane_bytes knows, 3 or a power of two lanes,
 * at most 64 bytes.
 */
bool valid_vector(const SemType *lane, long long lanes);

/** The lanes C stores for a vector of `lanes` lanes: 4 for 3, since a register holds 4 (spec 7.11). */
int stored_lanes(int lanes);

/** The bytes of one lane of `lane`: a builtin's LP64 size, 8 for a `Float` `T`, `double`'s, else 0 (spec 7.11). */
size_t lane_bytes(const SemType *lane);

/** True for a type parameter with the bound std::ops' `Float`, qualified or not (spec 8.8). */
bool is_float_param(const SemType *type);

/** True for `float`, `double` and a type parameter bounded by std::ops' `Float`, qualified or not (spec 7.17, 8.8). */
bool is_float_or_double(const SemType *type);

/** True for unsigned integer builtins and `bool`. */
bool is_unsigned_builtin(BuiltinKind kind);

/** The width of an integer type in bits, its sign bit included (C23 6.2.6.2), on LP64 for the standard ones. */
uint32_t integer_width(const SemType *type);

/** An integer constant's value: every value of a 64-bit C type, exactly (spec 7.13). */
__extension__ typedef __int128 WideInt;

/** The magnitude of a WideInt, which holds that of the most negative value too. */
__extension__ typedef unsigned __int128 WideMagnitude;

/**
 * True if `type`, an unqualified builtin, holds `value` exactly on every 64-bit target (spec 7.13): an integer type by
 * its LP64 width, `_BitInt(N)` by N, `char` as 0 to 127, `bool` as 0 and 1, a real floating type when the value's
 * significant bits fit its significand (24 bits for float, 53 for double and long double). No other type holds one.
 */
bool holds_integer(const SemType *type, WideInt value);

/**
 * True if `to` holds every value of `from`, on every 64-bit target (spec 7.13): the same type, a real floating type of
 * no lower rank, or a built-in type that holds the least and the greatest value of the integer type `from`, of which
 * `char` has those of `signed char` and `unsigned char` both.
 */
bool holds_every_value(const SemType *to, const SemType *from);

/** `value` in decimal, which streams cannot print for a 128-bit integer. */
std::string decimal_text(WideInt value);

/**
 * `v` as a C expression of the same value: a decimal literal, with `u` above the greatest `long`; the least `long`, which
 * no literal spells, as `(-greatest - 1)`; and beyond 64 bits `high * 2^64 + low` in `int128_t`.
 */
std::string c_integer_text(WideInt v);

/** `[[a, b(1)]]` for the attributes C should see, or empty. Cove's own attributes are dropped. */
std::string attributes_text(const Attributes &attrs);

/**
 * The value of an integer literal's text, its digit separators and suffix ignored, `wb` included, or nullopt if it
 * does not fit 64 bits or is no integer.
 */
std::optional<uint64_t> integer_literal_value(std::string_view text);

/**
 * A vector type as C spells it without a typedef, from its lane type's C text and lane count (spec 7.11):
 * `typeof(float __attribute__((vector_size(4 * sizeof(float)))))`, or by `ext_vector_type(4)` for `ext`.
 */
std::string vector_spelling(const std::string &lane, long long lanes, bool ext = false);

/** A typedef's vector attribute, `[[gnu::vector_size(n)]]`, or null (spec 7.11). */
const Attribute *vector_attribute(const Attributes &attrs);

/**
 * The value of `text` if it is a decimal integer literal, as a lane count or an attribute's argument, read from its
 * first MAX_COUNT_DIGITS digits when longer, which is still more than any vector fits; else -1.
 */
long long decimal_count(std::string_view text);

/**
 * The vector of `lanes` lanes of `lane`, the count as written (spec 7.11), qualified as `lane` is, or unknown when the
 * frontend cannot see `lane`; null, with `problem` set to the message, when the lane type or count is not allowed.
 */
const SemType *vector_type(TypeTable &types, const SemType *lane, const std::string &lanes, std::string &problem);

/** The C name of the prelude's struct for a matrix: `cove_float_x3x4__` for `float<3,4>` (spec 7.17). */
std::string matrix_spelling(BuiltinKind element, long long columns, long long rows);

/**
 * The matrix of `element` that `written` writes, with its counts of columns and rows (spec 7.17), qualified as
 * `element` is; null, with `problem` set to the message, when a count is not allowed, `written` names its element by a
 * typedef, or the element is not `float`, `double` or a type parameter bounded by `ops::Float`.
 */
const SemType *matrix_type(TypeTable &types, const SemType *element, const Type &written, std::string &problem);

/**
 * The type a typedef with vector attribute `attr` declares over `lane` (spec 7.11): vector_type for the lanes its bytes
 * hold, or null, with `problem` set to the message, when the attribute does not fit.
 */
const SemType *vector_attribute_type(TypeTable &types, const Attribute &attr, const SemType *lane,
                                     std::string &problem);

/**
 * The mangled form of a type in a C name (spec 8.5): `unsigned_long`, `const_char_ptr`, `char_ptr_const`, `main__Vec2`,
 * `_IO_FILE`, `fn_int_to_int_end_ptr`, `float_x4` (spec 7.11). A function's parameters are joined by `_and_`, which
 * keeps `(long, long)` apart from `(long long)`, and its form ends in `_end`, so a `_ptr` after it applies to the
 * function, not to its result. Type checking lets no other kind of type be an argument.
 */
std::string mangled_type(const SemType *type);

/** The C name of a copy or an instance of `generic` for `args`: its C name and each argument's mangled form. */
std::string copy_c_name(const Symbol &generic, const std::vector<const SemType *> &args);

/**
 * `type` as a copy spells it in C: bare if it is an unqualified builtin, tag, vector or unknown type with a spelling,
 * else through `typeof` (spec 7.11, 8.5).
 */
std::string c_type_spelling(const SemType *type);

/**
 * How C spells `tag`'s own tag, a Cove tag a question writes, as libclang spells its record: `struct main__Pair` for a
 * tag without a name that a file-scope typedef declares (TagDecl::typedef_sym), whose type C may spell `main__Pair`;
 * else as C spells its type (spec 7.4).
 */
std::string c_tag_spelling(const TagInfo &tag);

/** True for a tag C has no name for, which a question defines by its fields: Cove's, or one a question's macro defines. */
bool is_unnamed(const TagInfo &tag);

/** True for a Cove tag with a name of its own declared in a block, which C spells by that name alone (C23 6.2.1). */
bool is_block_tag(const TagInfo &tag);

/**
 * A declaration of `name` with semantic type `type` as C spells it, for a question's definitions (CReader::ask): an
 * array has its length where Cove computes it, else one element, as a question then needs only its element type, or
 * with `lengths` none; an unknown type its C spelling (SemType::spelling).
 */
std::string c_declaration(const SemType *type, const std::string &name, bool lengths = false);

} // namespace cove
