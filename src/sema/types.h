#pragma once

#include <cstdint>
#include <deque>
#include <map>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "parse/ast.h"
#include "sema/symbols.h"

namespace cove {

enum class SemKind : uint8_t { Unknown, Builtin, Nullptr, Pointer, Array, Function, Tag, Results };

struct TagInfo;

/** A semantic type, with typedefs resolved. Owned by TypeTable. */
struct SemType {
    SemKind kind = SemKind::Unknown;
    uint8_t quals = 0;                       // QUAL_* bits from ast.h
    BuiltinKind builtin = BuiltinKind::Int;  // Builtin
    const SemType *base = nullptr;           // Pointer: pointee; Array: element; Function: return type
    std::vector<const SemType *> params;     // Function, after parameter adjustment
    bool variadic = false;                   // Function
    TagInfo *tag = nullptr;                  // Tag
    std::vector<const SemType *> results;    // Results: the element types (spec 6.2)
};

/** A named member of a struct or union. */
struct Field {
    std::string name;
    const SemType *type = nullptr;
    bool is_composed = false;  // declared with `compose` (spec 5.1)
};

enum class FieldsState : uint8_t { NotBuilt, Building, Built };

/** A struct, union or enum. There is one per tag, so pointer identity is type identity. */
struct TagInfo {
    TagKind kind = TagKind::Struct;
    std::string name;                  // in messages: `struct tm`, `div_t` if named by a typedef, `Self` in a trait
    const TagDecl *def = nullptr;      // the Cove definition with a body; null for C tags and unknown members
    FieldsState fields_state = FieldsState::NotBuilt;
    std::vector<Field> fields;         // own fields, C11 anonymous members flattened; see Checker::fields_of
    const Symbol *sym = nullptr;       // the module-level tag symbol, or a C struct's ImplTable::c_structs symbol
                                       // once an impl names it; else null
    const SemType *type = nullptr;     // the tag's type, made on first use
};

/** Owns every semantic type of the program. */
class TypeTable {
public:
    /** The type of anything the frontend cannot see: names from C headers, macros and the like. */
    const SemType *unknown();

    /** An unqualified builtin type. */
    const SemType *builtin(BuiltinKind kind);

    /** The type of `nullptr`. */
    const SemType *nullptr_type();

    /** `type` with `quals` added; `type` itself if there is nothing to add. */
    const SemType *with_quals(const SemType *type, uint8_t quals);

    /** `type` without any top-level qualifiers. */
    const SemType *without_quals(const SemType *type);

    const SemType *pointer_to(const SemType *pointee);
    const SemType *array_of(const SemType *element);
    const SemType *function(const SemType *result, std::vector<const SemType *> params, bool variadic);
    const SemType *tag_type(TagInfo &tag);

    /** The result of a function with a return type list: one type per value (spec 6.2). */
    const SemType *results(std::vector<const SemType *> elements);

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

    /** The tag `c_tag` made for `kind` and `name`, or null. Before type checking only the header reader makes them. */
    TagInfo *find_c_tag(TagKind kind, const std::string &name) const;

    /** Make `sym` the symbol of the C tag `tag`, which `tag_for_symbol(sym)` then returns (spec 3.7). */
    void attach_symbol(TagInfo &tag, const Symbol &sym);

    /** The placeholder tag for `Self` in `trait`'s declarations, one per trait (spec 3.3). */
    TagInfo &trait_self(const Symbol &trait);

    /** Array to pointer to its element, function to pointer to itself, anything else unchanged. */
    const SemType *decayed(const SemType *type);

    /** Integer promotion: small integers and enums become `int`; other arithmetic types stay; the rest is unknown. */
    const SemType *promoted(const SemType *type);

    /** The usual arithmetic conversions; unknown if either side is not arithmetic. */
    const SemType *common_arithmetic(const SemType *a, const SemType *b);

private:
    const SemType *make(SemType type);

    /** The pointer or array type (`kind`) over `base`, made on first use. */
    const SemType *derived(SemKind kind, const SemType *base);
    TagInfo &make_tag(TagKind kind, const std::string &name, const TagDecl *def);

    std::deque<SemType> _types;
    std::deque<TagInfo> _tags;
    const SemType *_unknown = nullptr;
    const SemType *_nullptr = nullptr;
    std::unordered_map<BuiltinKind, const SemType *> _builtins;
    std::map<std::pair<SemKind, const SemType *>, const SemType *> _derived;
    std::unordered_map<const Symbol *, TagInfo *> _symbol_tags;
    std::unordered_map<const TagDecl *, TagInfo *> _definition_tags;
    std::map<std::pair<TagKind, std::string>, TagInfo *> _c_tags;
    std::unordered_map<const Symbol *, TagInfo *> _trait_selves;
};

/** How a type is shown in diagnostics: `int`, `const char *`, `char[]`, `int (void)`, `struct Node`, `<unknown>`. */
std::string describe_type(const SemType *type);

bool is_void(const SemType *type);
bool is_integer(const SemType *type);     // integer builtins including bool and char, and enums
bool is_arithmetic(const SemType *type);  // is_integer, plus float, double and long double
bool is_record(const SemType *type);      // struct or union

/**
 * The struct a `compose` field of type `type` promotes from: an unqualified struct with a definition, in Cove or in a
 * C header; else null.
 */
TagInfo *composable_struct(const SemType *type);

bool same_type(const SemType *a, const SemType *b);  // structural, ignoring top-level quals; unknown equals nothing

/**
 * Type equality for trait signatures (spec 3.3): structural, with qualifiers compared below the top level of each
 * parameter and the return type, parameter lists and variadic-ness compared, the tag `self_placeholder` equal to
 * `self_type`, and unknown equal to anything.
 */
bool matches_trait_type(const SemType *trait, const SemType *impl, const TagInfo *self_placeholder,
                        const TagInfo *self_type);

/**
 * Equality of two return type lists (spec 6.2): the same length, each element compared as trait signatures compare a
 * result, ignoring top-level qualifiers, with unknown equal to anything.
 */
bool results_match(const SemType *a, const SemType *b);

} // namespace cove
