// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "support/source.h"

// The AST mirrors the source closely, because backend v0 re-emits it as C. Nodes are plain structs owned by the
// module's Ast arena and linked by raw pointers, chibicc style. Fields filled by later stages are marked
// "resolution" or "type checking"; the parser leaves them empty.

namespace cove {

struct Symbol;
struct CName;
struct MacroAnswer;
struct Expr;
struct Stmt;
struct Type;
struct TagDecl;
struct Decl;
struct DeclGroup;
struct Initializer;
struct Param;
struct Enumerator;
struct SemType;
struct TagInfo;
struct Field;
struct ImplDecl;
struct TraitDecl;
struct ImportBinding;  // sema/symbols.h
class Parser;

struct Ident {
    std::string name;
    Loc loc;
};

struct NamePath;

/**
 * A type parameter of a generic function, struct, impl or trait (spec 3.3, 8.1, 8.2, 8.6); a struct's or a function's
 * may have a default (spec 8.2).
 */
struct TypeParam {
    Ident name;

    /**
     * The traits after `:`, joined by `+`, each with its type arguments (spec 8.7); resolution binds each, the
     * checker's lower_trait_arguments each `type_arg_types`.
     */
    std::vector<NamePath> bounds;

    /** The parser: the type after `=`, or null without a default (spec 8.2). */
    Type *default_type = nullptr;

    /** Collection (type_default): the default, lowered once in its generic's module, or null (spec 8.2). */
    const SemType *default_sem = nullptr;

    /** Collection: whether type_default has read the default, which `default_sem` then holds. */
    bool default_read = false;

    /** lower_trait_arguments: std::ops' `Key` if a bound of this list names this parameter its form (spec 7.7, 8.8). */
    const Symbol *key_trait = nullptr;
};

/** Resolution: the one declaration a name is bound to, of whichever kind; each accessor is null for another kind. */
class Binding {
public:
    Binding() = default;

    /** Bound to `declaration`, or for null to nothing. */
    template <typename Declaration> Binding(Declaration *declaration) {
        if (declaration != nullptr) {
            _to = declaration;
        }
    }

    Symbol *sym() const { return get<Symbol>(); }                // a module-level symbol
    Decl *decl() const { return get<Decl>(); }                   // a block-scope variable or typedef
    Param *param() const { return get<Param>(); }                // a function parameter
    TagDecl *tag() const { return get<TagDecl>(); }              // a block-scope struct, union or enum definition
    Enumerator *enumerator() const { return get<Enumerator>(); }  // a constant of a block-scope enum
    const TypeParam *type_param() const { return get<const TypeParam>(); }  // one of the enclosing generic (spec 8)
    TagInfo *c_tag() const { return get<TagInfo>(); }  // for `struct X`, the C tag its module's C file means (spec 2.4)

    /** A C header's declaration or macro, or a name other than a tag that a macro call declares (spec 2.4, 2.5). */
    const CName *c_name() const { return get<const CName>(); }

    /** True for a declaration of Cove's in a function, a type parameter included. */
    bool is_local() const {
        return decl() != nullptr || param() != nullptr || tag() != nullptr || enumerator() != nullptr ||
               type_param() != nullptr;
    }

    /** The written type of the variable, typedef, function or parameter of a function it names; null for another. */
    const Type *written_type() const;

    /** Equal when both are bound to the same declaration, or to none. */
    bool operator==(const Binding &) const = default;

private:
    template <typename Declaration> Declaration *get() const {
        Declaration *const *declaration = std::get_if<Declaration *>(&_to);

        return declaration != nullptr ? *declaration : nullptr;
    }

    std::variant<std::monostate, Symbol *, Decl *, Param *, TagDecl *, Enumerator *, const TypeParam *, const CName *,
                 TagInfo *>
        _to;
};

/** Resolution: what a segment before a name's last names, in `T::f`, `T::Tr::f` and `Tr::m` (spec 3.4). */
struct Qualifier {
    /** A struct, typedef, generic or trait, a type of a block around the name, or a C typedef (spec 3.4, 3.7). */
    Binding to{};

    /** The type `T` names in `T::f` (resolve's qualifier_type), whose functions it reaches (functions_of). */
    const SemType *type = nullptr;

    /** What an import binds this segment to where the reference to the trait of `T::Tr::f` starts here, or null. */
    const ImportBinding *import = nullptr;
};

/** What a question about a macro's expansion says of whether it is a null pointer constant (Expr::null_pointer). */
enum class NullAnswer : uint8_t { NotAsked, Yes, No, CannotTell };

/** How C uses a name once macros expand, as a set (spec 2.4). */
enum MacroUse : uint8_t {
    Called = 1,  // `(` follows it, so a function-like macro of its name expands
    Bare = 2,    // it stays a name: no `(` follows it, or it stands in its own macro's expansion
    Untold = 4,  // libclang's expansion of the macro call whose argument holds it does not tell whether C expands it
};

/**
 * A part of a node that few nodes have, made by the first write. `->` reads it, or an empty one where the node has
 * none, so a reader never asks which.
 */
template <typename T> class Rare {
public:
    Rare() = default;
    Rare(Rare &&) = default;
    Rare &operator=(Rare &&) = default;
    Rare(const Rare &other) : _value(other._value ? std::make_unique<T>(*other._value) : nullptr) {}
    Rare &operator=(const Rare &other) { return *this = Rare(other); }

    const T *operator->() const { return _value ? _value.get() : &NONE; }
    const T &operator*() const { return *operator->(); }

    /** The part to write to, made if there is none. What `->` gave before may be the empty one: read it again. */
    T &edit() { return _value ? *_value : *(_value = std::make_unique<T>()); }

    /** Set `member` to `value`, without making a part only to hold the default. */
    template <typename M> void set(M T::*member, std::type_identity_t<M> value) {
        if (_value || value != M{}) {
            edit().*member = std::move(value);
        }
    }

private:
    static inline const T NONE{};
    std::unique_ptr<T> _value;
};

/**
 * A list that few nodes have anything in, which takes one pointer where it is empty, not a vector's three. It reads as
 * the vector it converts to; `edit` gives that vector to change, and a loop over a list that is not const its items.
 */
template <typename T> class RareList {
public:
    RareList &operator=(std::vector<T> items) {
        if (!empty() || !items.empty()) {
            edit() = std::move(items);
        }

        return *this;
    }

    operator const std::vector<T> &() const { return *_items; }
    const std::vector<T> &get() const { return *_items; }
    std::vector<T> &edit() { return _items.edit(); }

    bool empty() const { return _items->empty(); }
    size_t size() const { return _items->size(); }
    const T &operator[](size_t i) const { return (*_items)[i]; }
    const T &front() const { return _items->front(); }
    const T &back() const { return _items->back(); }
    const T *begin() const { return _items->data(); }
    const T *end() const { return begin() + size(); }
    T *begin() { return const_cast<T *>(std::as_const(*this).begin()); }
    T *end() { return begin() + size(); }
    void push_back(T item) { edit().push_back(std::move(item)); }

private:
    Rare<std::vector<T>> _items;
};

/** What few names have (NamePath::rare). */
struct NameDetails {
    /**
     * Resolution: for a use of an object-like macro, or the callee of a function-like one's call, each local,
     * parameter and block-scope tag its expansion names there, through the macros it reaches, by name, which the
     * checker declares to libclang in its questions about the use (spec 2.4); a name twice where it names both a
     * variable and a tag, which C keeps apart (C23 6.2.3). For a macro's argument kept as its tokens, each name of them
     * that Cove binds, with its local if it is one (Checker::misread). A Cove declaration counts as a local.
     */
    std::vector<std::pair<std::string, Binding>> expansion_locals;

    /**
     * Resolution: for `Self` and `Self::` in an impl, the impl, whose head names the declaration `Self` stands for, for
     * cove check --index; null otherwise.
     */
    const ImplDecl *self_impl = nullptr;

    /**
     * Resolution: for the impl forms `T::f`, `T::Tr::f` and `Tr::m`, one per segment before the last, empty for a
     * module's and for `Self`, whose impl self_impl gives; empty for any other name.
     */
    std::vector<Qualifier> qualifiers;

    /**
     * Resolution: for a name bound to a function-like macro, the C declaration the macro hides, which the name binds
     * where C leaves it a name (settle_expansion); null for none.
     */
    const CName *c_hidden = nullptr;

    /** Parser: the type arguments of a generic struct before `::`, `<int>` in `Stack<int>::new` (spec 8.6). */
    std::vector<Type *> head_type_args;

    /**
     * Type checking: head_type_args lowered, as type_arg_types are; or, for a typedef of an instance before `::`, its
     * type arguments, which resolution sets (spec 8.6).
     */
    std::vector<const SemType *> head_type_arg_types;
};

/** A possibly qualified name as written, `x` or `geo::Vec2`. */
struct NamePath {
    std::vector<Ident> segments;

    /** Resolution: a local's, a module's, or else a C declaration (spec 2.4, 2.5); nothing in error. */
    Binding to;

    /** Resolution: what an import binds the first segment to (spec 2.5); null for none, as for a C name alone. */
    const ImportBinding *import = nullptr;

    /**
     * Resolution: a name no declaration it sees gives, which Cove leaves to the C compiler without asking it: a
     * reserved name its C file declares but does not make visible (spec 2.4 rule 4).
     */
    bool left_to_c = false;

    /** Resolution: C gives the name (bind_c_name), which messages and the generated C spell without its `m::`. */
    bool from_c = false;

    /** Resolution: the lookup of this name at file scope has reported an error. */
    bool reported = false;

    /** Resolution: for a macro (expansion_locals), one its expansion reaches, or itself, holds a `#`. */
    bool stringizes = false;

    /** Resolution: the name, or for a macro one its expansion reaches, is `__builtin_constant_p`. */
    bool asks_constant = false;

    /** Resolution: a symbol found by its C name: an `[[export]]` name, or a tag the generated C defines (spec 2.4). */
    bool by_c_name = false;

    /**
     * Resolution: the name stands in an expansion call's arguments (is_expansion_call), bound to a function-like macro,
     * and printing settles what it names by how C uses it there (settle_expansion, spec 2.4).
     */
    bool printing_settles = false;

    /** Parser: the type arguments written after the name, `<int, Vec2>` (spec 8.3); empty if none. */
    RareList<Type *> type_args;

    /** Type checking: the type arguments lowered, with `Param` types inside a generic declaration. */
    RareList<const SemType *> type_arg_types;

    Rare<NameDetails> rare;

    /** What an import binds segment `i` to, where a reference looked up at file scope starts there, or null. */
    const ImportBinding *import_at(size_t i) const {
        return i == 0 ? import : i < rare->qualifiers.size() ? rare->qualifiers[i].import : nullptr;
    }

    /** Where messages place the name: at its first segment, or at a C name itself (from_c). */
    Loc loc() const;
    bool is_qualified() const;

    /** The source spelling, segments joined with `::`, or a C name alone (from_c). */
    std::string spelling() const;
};

/** A C23 attribute, `[[prefix::name(args)]]`. */
struct Attribute {
    /** Canonical: `gnu` for `gnu::` and `__gnu__::`; empty without a prefix. */
    std::string prefix;

    /** Canonical: `format` for `format` and `__format__` (C23 6.7.13.1). */
    std::string name;

    /** As written, `gnu::__format__`, which the generated C keeps. */
    std::string spelling;

    /** Each argument, split at a `,` outside parentheses (Parser::comma_pieces), as tokens_text spells it. */
    std::vector<std::string> args;
    bool has_args = false;
    Loc loc;
};

using Attributes = std::vector<Attribute>;
using RareAttributes = RareList<Attribute>;

/** Find one of Cove's attributes, which have one spelling, by that spelling, or return null. */
const Attribute *find_attribute(const Attributes &attrs, std::string_view name);

/**
 * True for attributes Cove consumes itself (`export`, `discardable`, `inline`, `test`, `bench`, `exact`), spelled only
 * as written, and never passes to the C compiler.
 */
bool is_cove_attribute(const Attribute &attr);

/** The error for `[[commutative]]` where it means nothing (spec 8.8). */
constexpr const char *COMMUTATIVE_PLACE_ERROR =
    "'[[commutative]]' goes before 'add' or 'mul' in an impl of 'Add' or 'Mul' from std::ops for two types, as in "
    "'impl ops::Mul<int> for Money' (spec 8.8)";

/** An attribute name or prefix as C23 6.7.13.1 reads it: `format` for `__format__`, `gnu` for `__gnu__`. */
std::string canonical_attribute_name(std::string_view name);

enum class BuiltinKind : uint8_t {
    Void,
    Bool,
    Char,
    SignedChar,
    UnsignedChar,
    Short,
    UnsignedShort,
    Int,
    UnsignedInt,
    Long,
    UnsignedLong,
    LongLong,
    UnsignedLongLong,
    Int128,
    UnsignedInt128,
    Float,
    Double,
    LongDouble,
    FloatComplex,
    DoubleComplex,
    LongDoubleComplex,
    BitInt,
    UnsignedBitInt,
};

/** The language a type is written in: Cove's, for messages, hover and mangled names, or C's, for the generated C. */
enum class Spelling : uint8_t { Cove, C };

/**
 * A builtin type as `spelling` writes it, without a bit-precise width: `double complex` and `unsigned bitint` in Cove,
 * `double _Complex` and `unsigned _BitInt` in C; 128-bit integers as `cove_types.h` names them in both.
 */
std::string_view builtin_spelling(BuiltinKind kind, Spelling spelling);

/** Type qualifier bits. */
enum : uint8_t {
    QUAL_CONST = 1 << 0,
    QUAL_VOLATILE = 1 << 1,
    QUAL_RESTRICT = 1 << 2,
    QUAL_ATOMIC = 1 << 3,
};

/**
 * Qualifier keywords as `spelling` writes them, each followed by a space: `const atomic ` in Cove, `const _Atomic ` in
 * C.
 */
std::string qualifiers_text(uint8_t quals, Spelling spelling);

/** Storage-class specifier bits. */
enum : uint8_t {
    STORAGE_TYPEDEF = 1 << 0,
    STORAGE_EXTERN = 1 << 1,
    STORAGE_STATIC = 1 << 2,
    STORAGE_AUTO = 1 << 3,
    STORAGE_THREAD_LOCAL = 1 << 4,
    STORAGE_CONSTEXPR = 1 << 5,
};

enum class TypeKind : uint8_t {
    // Base kinds, produced by declaration specifiers.
    Builtin,
    Named,
    Tag,
    Typeof,
    /** A call of a function-like macro that names a type, `VEC(int)` (spec 2.4); see TypeDetails::macro_text. */
    Macro,
    AtomicSpecifier,
    /** No type specifier, only `auto`: C23 type inference. */
    Inferred,
    /** A return type list `(T1, T2, …)`, only as a function's return type (spec 6.2); see Type::results. */
    Results,

    // Derived kinds, produced by declarators.
    Pointer,
    Array,
    Function,
};

/** True for kinds produced by declarators rather than specifiers. */
bool is_derived(TypeKind kind);

/** The shared base under the layers a declarator added to `type`. T is Type or const Type. */
template <typename T>
T *innermost(T *type) {
    while (is_derived(type->kind)) {
        type = type->base;
    }

    return type;
}

/** `type` under its pointer layers: `T` of `T **`. */
const Type *under_pointers(const Type *type);

struct Param {
    Ident name;

    /**
     * Parser: the first token of the parameter's declaration, for cove check --extract; none for `self` and a named
     * variadic parameter.
     */
    Loc loc;

    Type *type = nullptr;
    RareAttributes attrs;

    /** `inline` among its specifiers: a copy of its generic function per function its argument names (spec 8.1). */
    bool is_inline = false;
    Loc inline_loc;  // Parser: the `inline` token, where the checker reports a misplaced one

    /** Type checking: the parameter's type after adjustment, for cove check --index; null until checked. */
    const SemType *sem = nullptr;

    /** Parser: the default's `= value`, its expr parsed in pass 2; null for none (spec 7.15). */
    Initializer *default_value = nullptr;

    /** Type checking: what a call that leaves the parameter out passes (spec 7.15). */
    const Expr *default_arg = nullptr;
};

/** The rule a vector's or matrix's counts break: the parser reports no number, the checker another (7.11, 7.17). */
inline constexpr std::string_view LANE_COUNT_RULE =
    "a vector's lane count and a matrix's counts are decimal integer literals, as in 'float<4>' and 'float<3,4>' "
    "(spec 7.11, 7.17)";

/** What few types have (Type::rare). */
struct TypeDetails {
    /**
     * A base kind: the lane count `4` of `float<4>`, which makes a vector of this type, or the row count `4` of
     * `float<3,4>`, the lanes of its columns, and its place (spec 7.11).
     */
    Ident lanes;

    /** A base kind: the column count `3` of `float<3,4>`, a matrix of 3 columns of `float<4>`; empty if none (7.17). */
    Ident columns;

    /** Macro: the call as Parser::macro_call_text writes it, printed as written; `name` is the macro's name. */
    std::string macro_text;

    /** Macro: libclang's last answer about the call, whose references unused imports reads (Checker::macro_type). */
    const MacroAnswer *macro_answer = nullptr;

    /** Resolution, Macro in a body: what the call declares besides, as StmtDetails::declared. */
    std::vector<CName *> declared;

    // Typeof: exactly one of the two operands is set.
    Expr *typeof_expr = nullptr;
    Type *typeof_type = nullptr;
    bool typeof_unqual = false;

    Loc star_loc;  // Array: the `*` of `[*]`, which the checker reports (spec 7.1); empty for none

    /**
     * Function: the named variadic parameter `...args`, of type `va_list` as written (spec 7.6); its name is empty for
     * plain `...`.
     */
    Param va_param;
};

/**
 * A type as written.
 *
 * Declarators build derived types around a shared base: in `int *a, b[2];` both declarators' types bottom out in the
 * same Builtin node, which the emitter prints once as the declaration specifiers.
 */
struct Type {
    [[no_unique_address]] Loc loc;

    // The kind and the flags, together so that no space is lost between them.
    TypeKind kind = TypeKind::Builtin;
    uint8_t quals = 0;
    BuiltinKind builtin = BuiltinKind::Int;  // Builtin
    uint8_t array_quals = 0;                 // Array
    bool array_static = false;               // Array
    bool variadic = false;                   // Function

    /** Type checking: the C compiler judges the length (computed_length_type), as one a header macro gives (spec 7.1). */
    bool computed_length = false;

    RareAttributes attrs;
    Rare<TypeDetails> rare;

    // Builtin
    Expr *bitint_width = nullptr;

    // Named: a typedef name or a struct tag used as a type name (spec 7.1).
    NamePath name;

    // Tag: a struct/union/enum reference or definition.
    TagDecl *tag = nullptr;

    // Pointer, Array, Function (return type), AtomicSpecifier (operand)
    Type *base = nullptr;

    // Array
    Expr *array_size = nullptr;

    // Function
    RareList<Param> params;

    // Results: the element types, in order (spec 6.2).
    RareList<Type *> results;

    /** Function: its `)`, where the scope of its parameters ends (C23 6.2.1). */
    Loc end_loc;

    /** Function: the `,` between each two of its parameters, for cove check --index's `item` lines. */
    RareList<Loc> commas;
};

enum class TagKind : uint8_t {
    Struct,
    Union,
    Enum,
};

/** The keyword for a tag kind. */
std::string_view tag_keyword(TagKind kind);

struct Enumerator {
    Ident name;
    Expr *value = nullptr;
    Attributes attrs;

    /** Collection: the symbol of a file-scope enum's constant; null at block scope. */
    Symbol *sym = nullptr;

    /** Parser: the enum that declares it. */
    const TagDecl *owner = nullptr;

    /** Parser: the place after its value's last token, or its name's, for cove check --index's span lines. */
    Loc end;
};

/** A `struct`/`union`/`enum` specifier: a reference (`struct X`) or a definition with a body. */
struct TagDecl {
    TagKind kind = TagKind::Struct;
    Loc loc;
    Attributes attrs;

    /** The tag name; empty for anonymous definitions. Resolution fills sym. */
    NamePath name;

    bool has_body = false;
    Loc body_end;
    bool in_body = false;  // Resolution: as DeclGroup::in_body

    /** Parser: the place after the head's last token, before its `{`, for cove check --index's span lines. */
    Loc signature_end;
    std::vector<DeclGroup *> members;

    /** A generic struct's type parameters (spec 8.2). */
    std::vector<TypeParam> type_params;
    std::vector<Enumerator> enumerators;

    /** C23 fixed underlying type, `enum E : unsigned char { ... }`. */
    Type *enum_base = nullptr;

    /**
     * Collection: for a definition without a tag at file scope, the typedef that declares it as itself or through
     * pointers, as `Pair` of `typedef struct { … } Pair;` or `NodePtr` of `typedef struct { … } *NodePtr;`, whose C
     * name is its tag in the generated C and in questions (spec 7.4); else null.
     */
    const Symbol *typedef_sym = nullptr;

    /** Resolution: for a block-scope `struct X;`, the definition of X later in its block (C23 6.7.2.3); else null. */
    const TagDecl *completed_by = nullptr;

    bool has_name() const;
};

/** What few function definitions have (Decl::rare). */
struct DeclDetails {
    /**
     * Parser, for a function definition marked `[[cpu]]`: its instruction sets in the order written, each its names
     * sorted and joined by `,`, as `avx2,bmi2`; empty for any other declaration (spec 7.18).
     */
    std::vector<std::string> cpu_sets;

    /** Type checking: its first `static` local that is not const, else an empty name. */
    Ident static_local;

    /** Type checking: its first use of a `static` function or variable of its module. */
    Ident static_name;

    /**
     * Resolution: the first macro its body's expansions reach, not by a call of its own, whose `##` pastes an argument,
     * which only another macro's expansion gives (spec 8.5), at the name that reaches it, and the macro of that name.
     */
    Ident unseen_paste;
    std::string unseen_paste_via;
};

/** One declarator of a declaration: a variable, function, typedef or struct member. */
struct Decl {
    Ident name;
    Type *type = nullptr;
    RareAttributes attrs;
    Initializer *init = nullptr;      // null until pass 2 parses it at file scope (has_init)
    Expr *bit_width = nullptr;
    DeclGroup *group = nullptr;

    /**
     * Parser: the place after the declarator's last token, before a body, `=`, `;` or `,`, for cove check --index's
     * span lines.
     */
    [[no_unique_address]] Loc signature_end;

    /** Parser: the token its body starts at, which pass 2 parses. */
    uint32_t body_begin = 0;

    /** Parser: the declaration's `;`, or its body's `}`. */
    [[no_unique_address]] Loc end_loc;

    // The flags, together so that no space is lost between them.
    bool has_init = false;  // the declarator has an `=` initializer
    bool has_body = false;

    /**
     * Resolution, for a block's typedef: a use before `::` or in type arguments, which the generated C spells by the
     * type, so that the C compiler may see no use of it.
     */
    bool used_by_type = false;

    /** Impl and trait functions: true for methods, which get the generated first parameter `self` (spec 3.1). */
    bool has_self = false;

    /** Methods: true when declared `const` after the parameter list, so `self` is a `const Self *` (spec 3.1). */
    bool const_self = false;

    /**
     * Type checking: an `[[inline]]` call names this function, which is not generic, so the backend emits its
     * always-inline copy (spec 7.5).
     */
    bool forced_copy = false;

    /** Type checking, for a function definition: a test mocks it, so it tests its hook (spec 7.9). */
    bool is_mocked = false;

    /**
     * Type checking, for a function definition: true if it returns void, so a wrapper of its va_list variant returns
     * nothing (spec 7.6).
     */
    bool returns_void = false;

    /** Function body. Null until pass 2 parses it. */
    Stmt *body = nullptr;

    /** Resolution. */
    Symbol *sym = nullptr;

    /** Type checking: the type it declares, for cove check --index; null until checked. */
    const SemType *sem = nullptr;

    /** A generic function's type parameters (spec 8.1). */
    RareList<TypeParam> type_params;

    Rare<DeclDetails> rare;

    bool is_function() const;

    /**
     * True for a function declared with a named variadic parameter, `...args`; a definition then has a va_list variant
     * (spec 7.6).
     */
    bool has_va_param() const;
};

enum class GroupKind : uint8_t {
    Declarations,
    StaticAssert,
    /** A preprocessor line, passed through verbatim. */
    Directive,
    /** `impl T { ... }` or `impl Tr for T { ... }` at file scope (spec 3.2, 3.3); see DeclGroup::impl. */
    Impl,
    /** `trait Tr { ... }` at file scope (spec 3.3); see DeclGroup::trait. */
    Trait,
};

/**
 * One declaration: specifiers plus at most one declarator, since Cove has no declaration lists (spec 7.3).
 *
 * Static assertions and preprocessor lines are groups too, so every place that holds declarations (file scope,
 * blocks, struct bodies) can hold them. Impl and trait blocks are groups too, at file scope only, so the file's items
 * stay one list in source order.
 */
struct DeclGroup {
    GroupKind kind = GroupKind::Declarations;
    Loc loc;
    RareAttributes attrs;
    uint8_t storage = 0;
    bool is_inline = false;
    Loc inline_loc;  // Parser: the `inline` token, which a parameter's errors point at
    Type *align_type = nullptr;
    Expr *align_expr = nullptr;
    Type *base = nullptr;
    /** What it declares; null for a tag alone, `struct S { … };`, and for no declaration. */
    Decl *decl = nullptr;

    // StaticAssert
    Expr *assert_cond = nullptr;
    Expr *assert_message = nullptr;

    // Directive
    std::string directive;

    // Impl, Trait
    ImplDecl *impl = nullptr;
    TraitDecl *trait = nullptr;

    /** A `compose T name;` struct member (spec 5.1): `base` is the type name T and `decl` the field. */
    bool is_compose = false;
    bool in_body = false;  // Resolution: declared inside a function body, so it is checked in its turn there

    /** The tag this group's specifiers define (has a body), or null. */
    TagDecl *defined_tag() const;
};

/** An impl block (spec 3.2, 3.3). It ends at its closing brace (spec 7.2). */
struct ImplDecl {
    Loc loc;

    /** The type parameters of a generic impl, `impl<T>` (spec 8.6); empty otherwise. */
    std::vector<TypeParam> type_params;

    /**
     * The struct the functions attach to, possibly qualified, with the type arguments of a generic impl's head or of
     * one instance (spec 8.6). Collection binds it to the symbol it names as written, the typedef in `impl Vec2T` and
     * the generic in `impl Stack<int>`; resolution a C name or tag.
     */
    NamePath target;

    /** True when the target is written `struct X` (spec 3.7): X is then looked up as a struct tag. */
    bool target_is_tag = false;

    /** An impl on a built-in or pointer type written as a type name, `int` or `const char *`; else null (spec 3.8). */
    Type *type = nullptr;

    /** Collection: the symbol of the type the functions attach to, which a head reaches also by a typedef (spec 3). */
    Symbol *type_sym = nullptr;

    /**
     * The trait implemented, possibly qualified, with its type arguments (spec 3.3); empty for an inherent impl.
     * Collection binds it; the checker's lower_trait_arguments fills `type_arg_types`.
     */
    NamePath trait;

    /** Parser: the place after the head's last token, before its `{`, for cove check --index's span lines. */
    Loc signature_end;

    /** Function definitions (one per group) and preprocessor lines, in source order. */
    std::vector<DeclGroup *> items;

    /** Its `}`. */
    Loc end_loc;

    /** True for `impl Tr for T`, false for an inherent `impl T`. */
    bool is_trait_impl() const;
};

/** A trait declaration (spec 3.3). It ends at its closing brace (spec 7.2). */
struct TraitDecl {
    Loc loc;
    Ident name;

    /** The type parameters after the name, `trait Tr<T>` (spec 3.3); empty otherwise. */
    std::vector<TypeParam> type_params;

    /** What `Self` lowers to in the trait's declarations, a type parameter named `Self` (spec 3.3, 8.7). */
    TypeParam self_param;

    /** Parser: the place after the head's last token, before its `{`, for cove check --index's span lines. */
    Loc signature_end;

    /** Function declarations and preprocessor lines, in source order. */
    std::vector<DeclGroup *> items;

    /** Its `}`. */
    Loc end_loc;

    /** Collection: the trait's symbol. */
    Symbol *sym = nullptr;
};

struct Designator {
    bool is_field = false;
    Ident field;
    Expr *index = nullptr;

    /**
     * Type checking: for a promoted field designator, the composed fields before it, dotted: `outer.base` (5.5); for an
     * index into a matrix the list's own braces do not open, `c`, the array of its columns (7.17).
     */
    std::string composed_path;

    /** Type checking: for a field designator, the field it names, for cove check --index; else null. */
    const Field *named_field = nullptr;
};

struct InitItem {
    std::vector<Designator> designators;
    Initializer *value = nullptr;
};

/** An initializer: an expression, or a brace list. */
struct Initializer {
    Loc loc;
    Expr *expr = nullptr;
    bool is_list = false;
    bool completes = false;  // type checking: it gives an array the length its type lacks (completed_array)
    RareList<InitItem> items;

    /** Type checking: for a brace list of a vector that spreads a vector item, that vector type, unqualified (7.11). */
    const SemType *spread_type = nullptr;

    /** Type checking: a brace list of a matrix, whose columns C holds in its struct's array member `c` (7.17). */
    bool columns = false;

    /** The offset after its last byte, its `}` for a list, for the text a fix shows (spec 5.5). */
    uint32_t end = 0;
};

/** How a function-like macro's expansion uses one argument, as libclang reads it from marker probes (spec 2.4). */
struct MacroRole {
    enum Kind : uint8_t {
        Value,    // C looks the name up where a value, or either a value or a type, may stand
        Type,     // C looks the name up where only a type may stand: `T` in `va_arg(ap, T)`
        Member,   // a member name, or a `.`/`[]` path, of argument `base`: `m` in `offsetof(T, m)`
        Other,    // C looks nothing up: dropped, stringized, pasted, a name it declares, a label or a tag
        Unknown,  // libclang does not know the callee, which only the C compiler may know
    };

    Kind kind = Value;
    uint8_t base = 0;  // Member: the argument, counted from 0, whose members the name is

    /**
     * Read only where the call initializes an object, in a brace list C rejects as a statement: a marker is a name,
     * which fits also where C takes a designator or an operator, so an argument that does not parse as `kind` is Other.
     * An Other one may be looked up after all, behind a syntax error in both.
     */
    bool perhaps = false;

    bool operator==(const MacroRole &) const = default;
};

enum class ExprKind : uint8_t {
    Name,
    IntLiteral,
    FloatLiteral,
    CharLiteral,
    StringLiteral,
    BoolLiteral,
    NullptrLiteral,
    Paren,
    Unary,
    PostIncDec,
    Binary,
    Assign,
    Conditional,
    Comma,
    Call,
    Index,
    Member,
    Cast,
    CompoundLiteral,
    SizeofExpr,
    SizeofType,
    AlignofType,
    /** A type name as a call argument, for a macro such as `va_arg` (spec 2.4); the type is in `type`. */
    TypeArg,
    /**
     * An argument of a macro call kept as written, in macro_arg_text: empty, or not looked up by C (spec 2.4); or an
     * operand missing in a call being typed, which the parser reported.
     */
    MacroTokens,
    /** `a ?? b` (spec 4.4): `lhs` and `rhs`. */
    Coalesce,
    /** A chain, `p?.a.b` (spec 4.4): `lhs` is the postfix expression from the first `?.` on; `loc` is that `?.`. */
    Chain,
};

/** The letters of a swizzle, naming lanes 0 to 3 (spec 7.11). */
constexpr std::string_view SWIZZLE_LETTERS = "xyzw";

/** The most letters a swizzle has: one per lane `xyzw` names (spec 7.11). */
constexpr size_t MAX_SWIZZLE_LETTERS = 4;

/** True for `name`, 1 to 4 of the letters `x`, `y`, `z` and `w`: a swizzle's shape (spec 7.11). */
inline bool swizzle_shaped(std::string_view name) {
    bool letters = name.find_first_not_of(SWIZZLE_LETTERS) == std::string_view::npos;

    return !name.empty() && name.size() <= MAX_SWIZZLE_LETTERS && letters;
}

/**
 * The levels of ExprDetails::temporary_types, a vector operation's and those of Ord's compare on a T (spec 7.11, 8.8).
 */
enum VectorTemporary : uint8_t {
    // a `==` or `!=`'s lane mask, a swizzle's object or write's value, compare's receiver, a matrix operation's left or
    // only operand
    VALUE_TEMPORARY = 0,
    // the address of the object a swizzle write stores into, compare's argument, a matrix operation's right operand
    ADDRESS_TEMPORARY = 1,
    SPREAD_TEMPORARY = 2,   // a vector item of a brace list, spread into lanes
};

/** How a method call passes its receiver as `self` (spec 3.4 step 6, 4.1 rule 4). */
enum class ReceiverKind : uint8_t {
    /** No implicit receiver: an ordinary call, or `Tr::m(p, args)`, where `p` is already the first argument. */
    None,
    /** `&x`: the receiver is a struct lvalue. */
    Address,
    /** The receiver after all but one auto-deref level: `p`, `*pp`, `**ppp`. */
    Pointer,
    /** `(struct T[1]){ x }`: the receiver is not an lvalue; the array decays to a pointer to the copy. */
    Temporary,
};

/** A named argument's name, `.name = value` in a call (spec 7.16). */
struct ArgName {
    Loc dot;                         // Parser: the `.`, where completion offers the names
    Ident name;                      // Parser: the name after `.`, empty at the `.` while none is typed
    bool finished = false;           // Parser: `=` follows the name; else the value is an empty MacroTokens
    const Param *param = nullptr;    // Type checking: the parameter it names, the trait's for a trait impl's function
    std::span<const Param> offered;  // Type checking: for one not finished, the parameters a name may take there
    const SemType *type = nullptr;   // Type checking: its parameter's type at the call, `Self` substituted

    /** Type checking: the types of the `offered` parameters at the call, `Self` substituted, for completion. */
    std::vector<const SemType *> offered_types;

    size_t position = 0;  // Type checking: with `param`, its place among the parameters after `self`, from 0
};

/**
 * What a call, or an operator with a struct or `T` operand, calls (CallDetails::callee). The type checker writes it
 * once, where it finds the callee; everything after it reads it here, never from the call's `lhs`.
 */
struct Callee {
    enum class Kind : uint8_t {
        None,      // a value of Cove's, as a pointer; C's own operator; or nothing, in error or never checked
        Function,  // the function a name is bound to, in parentheses too: `f(x)`, `m::f(x)`, `T::f(x)`
        Method,    // an impl's function on its receiver: `x.m()`, `Tr::m(p)`, an operator on a struct (spec 3.4, 8.8)
        Bound,     // a bound's on a `T`, for which each copy finds a function (bound_callee, spec 8.7, 8.8)
        C,         // what a name C gives stands for, a variable's value too, or a name nothing declares (spec 2.4)
    };

    Kind kind = Kind::None;
    const Symbol *sym = nullptr;     // Function, Method: the function; Bound: the trait
    const CName *c_name = nullptr;   // C: its declaration or macro; null for a name no header declares

    /** Function, Method, Bound: the one whose parameter names, defaults and `[[exact]]` apply (declaration_of). */
    const Decl *declaration = nullptr;

    /**
     * Method, Bound: the receiver's type, whose impl has the function: a struct, an instance, with the type parameters
     * of the enclosing generic still in it (spec 8.6), or the `T`.
     */
    const SemType *receiver_type = nullptr;

    /** An operator between two types (spec 8.8): the type its function's parameter points to; else null. */
    const SemType *other_type = nullptr;

    /** An operator between two types called for the other order: its right operand is the receiver. */
    bool turned = false;

    /** The Cove function it calls; null where a copy or C finds it, or a pointer holds it. */
    const Symbol *function() const { return kind == Kind::Function || kind == Kind::Method ? sym : nullptr; }

    /** True if it calls a function of an impl on its receiver: a type's, or in each copy a bound's. */
    bool has_receiver() const { return kind == Kind::Method || kind == Kind::Bound; }

    /** Method, Bound: the trait that declares the function; null for an inherent impl's. */
    const Symbol *trait() const;
};

/** What a call has, or an operator that calls an impl's function (Expr::called). */
struct CallDetails {
    /** Parser: a call's `)`, and the `,` between each two arguments, unless a macro's are split as C splits them. */
    Loc close;
    std::vector<Loc> commas;
    std::vector<ArgName> arg_names;  // Parser: the names of a call's last arg_names.size() arguments (spec 7.16)

    /**
     * Type checking: the C call's arguments after the receiver, null for the next written one, else the parameter whose
     * default goes there (spec 7.15); empty when the call leaves none out.
     */
    std::vector<const Param *> filled;

    Callee callee;  // Type checking
};

/** What a Member has (Expr::access). */
struct MemberDetails {
    Ident member;

    /** Parser: for Member, the place of its `.`, `->` or `?.`, which is also the member's when its name is missing. */
    Loc op_loc;

    /** Type checking: for `.m` found in a composed struct, the composed fields leading to it, dotted (5.2). */
    std::string composed_path;

    /** Type checking: for `.m` or `->m` naming a field, the field, for cove check --index; else null. */
    const Field *field = nullptr;
};

/** What few expressions of any kind have (Expr::rare). */
struct ExprDetails {
    /** Parser: an argument of a function-like macro call, its tokens as C's `#` would spell them (tokens_text). */
    std::string macro_arg_text;

    /**
     * Type checking: for a function-like macro's call, libclang's answer to its question (macro_call_type); for an
     * object-like macro asked about where it is used, the answer there (expansion_type, used_name_type).
     */
    const MacroAnswer *macro_answer = nullptr;

    /** Type checking: for a string literal converted to std::string's `Str` (spec 7.7), `Str`'s tag symbol. */
    const Symbol *str_literal = nullptr;

    /** Type checking: an array or `Slice<T>` converted to std::slice's `Slice` (7.14), its type before, else null. */
    const SemType *converted_from = nullptr;

    /**
     * Type checking: for a call of `<assert.h>`'s `assert` whose condition C evaluates, or a use of `__func__`,
     * `__FUNCTION__` or `__PRETTY_FUNCTION__`, the function the code is in, whose Cove name the printer writes (spec
     * 7.4); else null.
     */
    const Decl *in_function = nullptr;

    /**
     * Type checking: the type of each temporary a vector operation or a bound's `compare` stores a value in, by
     * VectorTemporary level, or a call with a format an argument with `text_types`, by its index in `args`; null for a
     * level it does not use (spec 7.6, 7.11, 8.8).
     */
    std::vector<const SemType *> temporary_types;

    /**
     * Type checking: for an argument under a `%s`, the types that it goes as length and data in, one or those of its
     * copies, and the most bytes the conversion prints, INT_MAX without a precision (spec 7.6).
     */
    std::set<const SemType *> text_types;
    int text_limit = 0;

    /**
     * Type checking: for an argument of a format that may be of a string type other than `Str`, the call of `as_str` on
     * it, which calls nothing until the argument is found under a `%s` (Checker::call_text_view).
     */
    Expr *text_view = nullptr;

    /** Type checking: for a format, the place in literal_text of the precision, or else the `s`, of each such `%s`. */
    std::map<size_t, const Expr *> text_conversions;
};

/**
 * An expression.
 *
 * One struct serves every kind. Operands: `lhs` is the only operand of unary kinds, Paren, casts and sizeof, the
 * callee of Call and the object of Member and Index; `rhs` is the right operand or index; `cond` is the condition of
 * Conditional, whose branches are `lhs` and `rhs`. `lhs` and `rhs` are the operands of Coalesce, and `lhs` the
 * postfix expression of Chain.
 */
struct Expr {
    [[no_unique_address]] Loc loc;

    /** Parser: the offsets of its first token and after its last one (Parser::finish); 0 for a `made` node. */
    uint32_t begin = 0;
    uint32_t end = 0;

    // The kind and the flags, together so that no space is lost between them.
    ExprKind kind = ExprKind::Name;

    /**
     * Backend: for a name or member printed in an expansion call, the MacroUse set of every printing of it
     * (settle_expansion, spec 2.4); 0 where none was asked.
     */
    uint8_t uses = 0;

    /** Type checking: for `x.m()`, how `x` is passed as `self`. */
    ReceiverKind receiver = ReceiverKind::None;

    /** Type checking: for an operator that calls an impl's function, how its right operand is passed, as `receiver`. */
    ReceiverKind rhs_receiver = ReceiverKind::None;

    /** Type checking: a call or operator of an `[[inline]]` statement, which calls always-inline copies (spec 7.5). */
    bool always_inline = false;

    /** Parser: a call whose last argument is written `...e`, forwarding e to the va_list variant (spec 7.6). */
    bool forwards_va = false;

    /** Parser: an argument of a macro call, how the expansion uses it; Value for any other argument. */
    MacroRole macro_role;

    /** Parser: how many of the C preprocessor's arguments this argument of a macro call spans (spec 2.4). */
    uint8_t macro_span = 1;

    /** Resolution: an argument of a macro call statement that reads a name the call declares (spec 2.4). */
    bool reads_declared : 1 = false;

    /** Parser: a call whose arguments the parser split as the C preprocessor does (parse_macro_arguments). */
    bool preprocessor_split : 1 = false;

    /** Type checking: a macro call whose value C can take the address of, an lvalue receiver (spec 3.4 step 6). */
    bool addressable = false;

    /** Type checking: a node the checker made (made_expr), written nowhere of its own, so its operands are its text. */
    bool made = false;

    /**
     * Type checking: for a macro call, or a macro typed with the locals it names, whether libclang reads it as a null
     * pointer constant (C23 6.3.2.3, MacroAnswer); CannotTell where a stand-in, never a constant, took an operand's place.
     */
    NullAnswer null_pointer = NullAnswer::NotAsked;

    /**
     * Resolution: whether the expression is in an argument of an expansion call (is_expansion_call), at any depth, as
     * written, where C may call a member a function-like macro spells; never in type arguments, which C does not see.
     */
    bool in_expansion = false;

    /** Parser: for Member, written `?.`, a `.` that first tests each pointer level for null (spec 4.4). */
    bool null_safe = false;

    /**
     * Parser: the expression is the left operand of `??`, the operand of `&`, or a value thrown away (`Parser::throw_away`),
     * where a chain may give a value that is not a pointer (spec 4.4). Only a Chain reads it.
     */
    bool any_chain_value = false;

    /** Type checking: for Coalesce, the left value is stored in a temporary and tested (spec 4.4, 7.4). */
    bool tests_value = false;

    /** Type checking: for a Member, a swizzle of a vector's lanes (spec 7.11). */
    bool swizzle = false;

    /**
     * Type checking: a product of a matrix by a matrix or a vector that C computes at run time, which the printer may
     * give a paired form beside its columns (spec 7.17); never one where C wants a constant.
     */
    bool pairable = false;

    /** Type checking: for `.`, how many pointer levels auto-deref removes from `lhs` (spec 4.1); 0 otherwise. */
    int auto_derefs = 0;

    /**
     * Operator spelling for Unary, PostIncDec, Binary, Assign and Member (`.` or `->`), and `:` for an Index that is a
     * sub-slice `x[a:b]`, whose start is `rhs` and end `cond`, either null when left out (spec 7.14).
     * A view of the source or of a literal, as a token's text is.
     */
    std::string_view op;

    /**
     * Literal spelling, in the source or kept by the module's Ast (keep_text): the token of a literal; empty for a
     * string literal of several pieces, adjacent literals and names next to them (`"%" PRId64`), which `args` holds
     * (literal_text).
     */
    std::string_view text;

    /** For a Member, only `type_args` and `type_arg_types` are used: a method's own type arguments (spec 8.6). */
    NamePath name;
    Expr *lhs = nullptr;
    Expr *rhs = nullptr;
    Expr *cond = nullptr;

    /** A call's arguments, or a string literal's pieces: one-token literals and one-segment names (spec 2.4). */
    RareList<Expr *> args;

    Rare<CallDetails> called;
    Rare<MemberDetails> access;
    Rare<ExprDetails> rare;

    /**
     * The C call's position, after the receiver, of written argument `written`: the written-th null of `filled`, else
     * `written` (spec 7.16).
     */
    size_t argument_position(size_t written) const;

    Type *type = nullptr;
    Initializer *init = nullptr;

    /** Type checking: the expression's semantic type; null until checked. Unknown for types from C or macros. */
    const SemType *sem = nullptr;
};

/** The expression a `.` and `[]` chain starts with, as a member designator's does: `b` in `b`, `base.x`, `a[1].y`. */
inline const Expr *designator_head(const Expr *expr) {
    while ((expr->kind == ExprKind::Member && expr->op == ".") || expr->kind == ExprKind::Index) {
        expr = expr->lhs;
    }

    return expr;
}

/** The object of `->` after `auto_derefs` levels of auto-deref: `p`, `(*pp)`, `(**ppp)` (spec 4.1). */
inline std::string arrow_object(const std::string &object, int auto_derefs) {
    if (auto_derefs <= 1) {
        return object;
    }

    return "(" + std::string(static_cast<size_t>(auto_derefs - 1), '*') + object + ")";
}

/**
 * True for a call a function-like macro's expansion reaches: one the parser split as the preprocessor does, or a call
 * of such a call, as `ID(f)(x)` (spec 2.4).
 */
inline bool is_expansion_call(const Expr &call) {
    return call.preprocessor_split || (call.lhs->kind == ExprKind::Call && is_expansion_call(*call.lhs));
}

enum class StmtKind : uint8_t {
    Compound,
    Expr,
    Decl,
    /** A destructuring declaration, `int n, Error e = f();` (spec 6.3). */
    Destructure,
    If,
    While,
    DoWhile,
    For,
    Switch,
    Case,
    Default,
    Break,
    Continue,
    Goto,
    Return,
    Label,
    /** `defer statement` (spec 7.12): `body` is the deferred statement. */
    Defer,
    Null,
};

/** What few statements have (Stmt::rare). */
struct StmtDetails {
    Ident label;  // Label, Goto

    /** Parsing: libclang's answer for an expression statement: a macro call that declares or heads a loop (2.4). */
    const MacroAnswer *macro_answer = nullptr;

    /** Resolution: what `macro_answer` declares, one C local (Module::c_locals) per name, which the checker types. */
    std::vector<CName *> declared;

    /** Type checking: for `return` in a function with a return type list (spec 6.2), that function. */
    const Decl *results_function = nullptr;

    /** Type checking: for a `return` with `defers`, the function it returns from, whose return type holds the value. */
    const Decl *function = nullptr;
};

/**
 * A statement.
 *
 * `expr` is the expression of Expr and Return, the condition of If/While/DoWhile/Switch/For, the value of Case and
 * the call of Destructure.
 * `body` is the then-branch, loop body, labeled statement or deferred statement of Defer; labeled statements may have no body when the label
 * ends a block (C23).
 * `end_loc` is the `}` of Compound, the `while` of DoWhile and the last token of For.
 */
struct Stmt {
    [[no_unique_address]] Loc loc;
    StmtKind kind = StmtKind::Null;

    /** Parsing: a For whose head is the macro call in `init`; `expr` and `inc` are null (spec 2.4). */
    bool heads_loop = false;

    /** Type checking: an expression statement `a, b = f();` whose call returns several values (spec 6.3). */
    bool destructures = false;

    RareAttributes attrs;
    Expr *expr = nullptr;
    Expr *inc = nullptr;
    Stmt *init = nullptr;
    Stmt *body = nullptr;
    Stmt *else_body = nullptr;
    RareList<Stmt *> items;
    DeclGroup *decl = nullptr;
    Loc end_loc;
    Rare<StmtDetails> rare;

    /** Destructure: one declaration per value, in order, each with one declarator; null for `_`. `expr` is the call. */
    RareList<DeclGroup *> elements;

    /**
     * Type checking: the `defer` statements whose deferred statements this statement runs as it leaves their scope, in
     * the order they run: at the `}` of a Compound, or before a `break`, `continue`, `goto` or `return` (spec 7.12).
     */
    RareList<const Stmt *> defers;

    /**
     * Type checking: the `?.` members and `??` whose temporaries are declared before this statement, inner ones first,
     * after the calls that pass a `Str` under `%s`, which those may hold (spec 7.4, 7.6).
     */
    RareList<const Expr *> temporaries;
};

// A run on std's tests makes 110,000 expressions, so each byte more costs it 110 KB; a block of the arena holds as many
// nodes as fit in 512 bytes (std::deque).
static_assert(sizeof(Expr) <= 256 && sizeof(Type) <= 192 && sizeof(Stmt) <= 128 && sizeof(Decl) <= 168);

/**
 * The operands of a chain of commas, left to right: `a, b, c` gives a, b and c. A parenthesized comma is one operand,
 * and any other expression gives itself (spec 6.2, 6.3).
 */
std::vector<Expr *> comma_operands(Expr *expr);

/** True for the unqualified name `_` as a destructuring target, which discards its value (spec 6.3). */
bool is_discard(const Expr *expr);

/** True for an element `T _` of a destructuring declaration, a typed discard, which declares no name (spec 6.3). */
bool is_typed_discard(const DeclGroup &element);

/** The C text of a string literal: its token, or its pieces joined by single spaces, a name as written (spec 2.4). */
std::string literal_text(const Expr &literal);

/** The precedence of the binary operator `op` by C23 6.5, from 1 for `||`, higher for one that binds tighter; else 0. */
int operator_precedence(std::string_view op);

/**
 * The swizzle of several lanes that `expr` is, or names lanes of through swizzles and subscripts, parentheses aside: a
 * new vector, so neither is an lvalue (spec 7.11); null if there is none.
 */
const Expr *lane_group_of(const Expr *expr);

/** The operand `e` stores into: an assignment's left side, the operand of `++` or `--`; else null. */
const Expr *written_operand(const Expr &e);

/**
 * A file-scope expression that pass 1 skips and pass 2 parses into its place, once every module's type names are
 * known (spec 2.3): it restores the parser's state at the expression's first token, parses it, and checks its end.
 */
using DeferredParse = std::function<void(Parser &)>;

/** An answer pass 1 had from the oracle about a declaration's own form, which pass 2 asks again (spec 2.3). */
struct PassOneAnswer {
    Loc loc;                          // the name's first token
    std::string module;               // its qualifier, empty for none
    std::string name;
    bool macro = false;               // a function-like macro call in a type's place, else names_type
    bool called = false;              // `(` follows the name
    bool answer = false;              // a type, or a macro
};

/** An entry of a doc statement (spec 2.8): a C name, a tag, or a member of a struct or union. */
struct CDocEntry {
    Loc loc;                         // its first token: the tag keyword, else the name
    std::string keyword;             // "struct", "union", "enum", or empty
    Ident name;                      // the name, or the tag's or typedef's name for a member
    Ident member;                    // the member's name; empty for none
    const CName *c_name = nullptr;   // Collection: the module's own C name, or the typedef a member is named by
    const TagInfo *tag = nullptr;    // Collection: the tag, or the struct or union a member belongs to
    const Field *field = nullptr;    // Collection: the member

    /** Its last name: the member's, else the name's or the tag's. */
    const Ident &last() const { return member.name.empty() ? name : member; }

    /** The name or tag it starts from: `memcpy`, `struct tm`, `div_t` of `div_t.quot`. */
    std::string base() const;

    /** How errors and the duplicate check name it: `memcpy`, `struct tm`, `struct tm.tm_year`, `div_t.quot`. */
    std::string key() const;
};

/** A doc statement (spec 2.8): `[[doc(a, struct b, c.d), optional]];` and the doc comment that documents them. */
struct CDoc {
    Loc loc;                         // its first `[`
    Loc end;                         // after its `;`
    bool optional = false;           // `, optional` after `doc(…)`
    std::vector<CDocEntry> entries;
    TextRange doc;                   // Collection: its doc comment (doc_comment)
};

/** Owns all AST nodes of one module and lists its top-level declarations in source order. */
class Ast {
    // std::deque never relocates elements on push_back, so node pointers stay valid.
    using Nodes =
        std::tuple<std::deque<Expr>, std::deque<Stmt>, std::deque<Type>, std::deque<TagDecl>, std::deque<Decl>,
                   std::deque<DeclGroup>, std::deque<Initializer>, std::deque<ImplDecl>, std::deque<TraitDecl>>;

public:
    std::vector<DeclGroup *> items;
    std::vector<CDoc> c_docs;                     // its doc statements, filled by pass 1 and never grown after it
    std::vector<DeferredParse> deferred;          // pass 1's file-scope expressions, in the order it skips them
    std::vector<PassOneAnswer> pass_one_answers;  // pass 1's answers about declarations' forms

    /** Every node of one kind, in the order they were made (cove check --index). */
    template <typename Node>
    const std::deque<Node> &all() const {
        return std::get<std::deque<Node>>(_nodes);
    }

    /** Every node of one kind, to fill in (collection's type defaults). */
    template <typename Node>
    std::deque<Node> &all() {
        return std::get<std::deque<Node>>(_nodes);
    }

    /** How many nodes of each kind there are, in the order of `_nodes`. */
    using NodeCounts = std::array<size_t, std::tuple_size_v<Nodes>>;

    /** The nodes made so far, for drop_nodes_after. */
    NodeCounts node_counts() const {
        return std::apply([](const auto &...nodes) { return NodeCounts{nodes.size()...}; }, _nodes);
    }

    /** Drop every node made since node_counts gave `counts`, which no node made before may point to. */
    void drop_nodes_after(const NodeCounts &counts) {
        auto drop = [count = counts.begin()](auto &nodes) mutable { nodes.resize(*count++); };
        std::apply([&](auto &...nodes) { (drop(nodes), ...); }, _nodes);
    }

    /** `text`, of an Expr whose text does not stand in the source, kept as long as the nodes. */
    std::string_view keep_text(std::string text) { return _texts.emplace_back(std::move(text)); }

    /** Make a node with default fields (a Decl). */
    template <typename Node>
    Node *make() {
        return &std::get<std::deque<Node>>(_nodes).emplace_back();
    }

    /** Make a node at `loc` (an Initializer, ImplDecl or TraitDecl). */
    template <typename Node>
    Node *make(const Loc &loc) {
        Node *node = make<Node>();
        node->loc = loc;

        return node;
    }

    /** Make a node of the given kind at `loc` (an Expr, Stmt, Type, TagDecl or DeclGroup). */
    template <typename Node, typename Kind>
    Node *make(Kind kind, const Loc &loc) {
        Node *node = make<Node>(loc);
        node->kind = kind;

        return node;
    }

    /** Call `visit` with every list of type parameters the module writes: functions', structs', impls', traits'. */
    template <typename Visit>
    void each_type_param_list(Visit &&visit) {
        visit_type_param_lists(*this, visit);
    }

    /** Call `visit` with every list of type parameters the module writes, read-only. */
    template <typename Visit>
    void each_type_param_list(Visit &&visit) const {
        visit_type_param_lists(*this, visit);
    }

private:
    /** each_type_param_list for a const or a mutable Ast. */
    template <typename Self, typename Visit>
    static void visit_type_param_lists(Self &ast, Visit &visit) {
        for (auto &decl : ast.template all<Decl>()) {
            visit(decl.type_params);
        }

        for (auto &tag : ast.template all<TagDecl>()) {
            visit(tag.type_params);
        }

        for (auto &impl : ast.template all<ImplDecl>()) {
            visit(impl.type_params);
        }

        for (auto &trait : ast.template all<TraitDecl>()) {
            visit(trait.type_params);
        }
    }

    Nodes _nodes;
    std::deque<std::string> _texts;
};

/** Call f with each expression of an initializer, through its brace lists; designators are left out. */
template <typename F> void for_initializer(const Initializer *init, F &&f) {
    if (init == nullptr) {
        return;
    }

    if (init->expr != nullptr) {
        f(init->expr);
    }

    for (const InitItem &item : init->items) {
        for_initializer(item.value, f);
    }
}

/** Call f with each expression directly in `expr`: its condition, operands, arguments and initializer's. */
template <typename F> void for_children(const Expr &expr, F &&f) {
    for (Expr *operand : {expr.cond, expr.lhs, expr.rhs}) {
        if (operand != nullptr) {
            f(operand);
        }
    }

    for (Expr *arg : expr.args) {
        f(arg);
    }

    for_initializer(expr.init, f);
}

/** `expr` without the parentheses around it; `E` is `Expr` or `const Expr`. */
template <typename E>
E *strip_parens(E *expr) {
    while (expr->kind == ExprKind::Paren) {
        expr = expr->lhs;
    }

    return expr;
}

} // namespace cove
