#include "sema/types.h"

namespace cove {

namespace {

/** Integer conversion ranks, low to high. A signed type and its unsigned partner share a rank. */
enum class IntegerRank : uint8_t { Bool, Char, Short, Int, Long, LongLong, NotInteger };

/** Real floating types, low to high. */
enum class FloatRank : uint8_t { Float, Double, LongDouble, NotFloating };

/** The conversion rank of an integer builtin, or NotInteger. */
IntegerRank integer_rank(BuiltinKind kind) {
    switch (kind) {
    case BuiltinKind::Bool:
        return IntegerRank::Bool;
    case BuiltinKind::Char:
    case BuiltinKind::SignedChar:
    case BuiltinKind::UnsignedChar:
        return IntegerRank::Char;
    case BuiltinKind::Short:
    case BuiltinKind::UnsignedShort:
        return IntegerRank::Short;
    case BuiltinKind::Int:
    case BuiltinKind::UnsignedInt:
        return IntegerRank::Int;
    case BuiltinKind::Long:
    case BuiltinKind::UnsignedLong:
        return IntegerRank::Long;
    case BuiltinKind::LongLong:
    case BuiltinKind::UnsignedLongLong:
        return IntegerRank::LongLong;
    case BuiltinKind::Void:
    case BuiltinKind::Float:
    case BuiltinKind::Double:
    case BuiltinKind::LongDouble:
    case BuiltinKind::FloatComplex:
    case BuiltinKind::DoubleComplex:
    case BuiltinKind::LongDoubleComplex:
    case BuiltinKind::Decimal32:
    case BuiltinKind::Decimal64:
    case BuiltinKind::Decimal128:
    case BuiltinKind::BitInt:
    case BuiltinKind::UnsignedBitInt:
        return IntegerRank::NotInteger;
    }

    return IntegerRank::NotInteger;
}

/** The rank of a real floating builtin, or NotFloating. */
FloatRank float_rank(BuiltinKind kind) {
    switch (kind) {
    case BuiltinKind::Float:
        return FloatRank::Float;
    case BuiltinKind::Double:
        return FloatRank::Double;
    case BuiltinKind::LongDouble:
        return FloatRank::LongDouble;
    case BuiltinKind::Void:
    case BuiltinKind::Bool:
    case BuiltinKind::Char:
    case BuiltinKind::SignedChar:
    case BuiltinKind::UnsignedChar:
    case BuiltinKind::Short:
    case BuiltinKind::UnsignedShort:
    case BuiltinKind::Int:
    case BuiltinKind::UnsignedInt:
    case BuiltinKind::Long:
    case BuiltinKind::UnsignedLong:
    case BuiltinKind::LongLong:
    case BuiltinKind::UnsignedLongLong:
    case BuiltinKind::FloatComplex:
    case BuiltinKind::DoubleComplex:
    case BuiltinKind::LongDoubleComplex:
    case BuiltinKind::Decimal32:
    case BuiltinKind::Decimal64:
    case BuiltinKind::Decimal128:
    case BuiltinKind::BitInt:
    case BuiltinKind::UnsignedBitInt:
        return FloatRank::NotFloating;
    }

    return FloatRank::NotFloating;
}

/** True for unsigned integer builtins and `bool`. */
bool is_unsigned_builtin(BuiltinKind kind) {
    switch (kind) {
    case BuiltinKind::Bool:
    case BuiltinKind::UnsignedChar:
    case BuiltinKind::UnsignedShort:
    case BuiltinKind::UnsignedInt:
    case BuiltinKind::UnsignedLong:
    case BuiltinKind::UnsignedLongLong:
        return true;
    case BuiltinKind::Void:
    case BuiltinKind::Char:
    case BuiltinKind::SignedChar:
    case BuiltinKind::Short:
    case BuiltinKind::Int:
    case BuiltinKind::Long:
    case BuiltinKind::LongLong:
    case BuiltinKind::Float:
    case BuiltinKind::Double:
    case BuiltinKind::LongDouble:
    case BuiltinKind::FloatComplex:
    case BuiltinKind::DoubleComplex:
    case BuiltinKind::LongDoubleComplex:
    case BuiltinKind::Decimal32:
    case BuiltinKind::Decimal64:
    case BuiltinKind::Decimal128:
    case BuiltinKind::BitInt:
    case BuiltinKind::UnsignedBitInt:
        return false;
    }

    return false;
}

/** True for enum types. */
bool is_enum(const SemType *type) {
    return type->kind == SemKind::Tag && type->tag->kind == TagKind::Enum;
}

/** True for real floating builtins. */
bool is_floating(const SemType *type) {
    return type->kind == SemKind::Builtin && float_rank(type->builtin) != FloatRank::NotFloating;
}

/** The qualifier keywords of `quals`, each followed by a space. */
std::string qualifier_prefix(uint8_t quals) {
    std::string out;

    if ((quals & QUAL_CONST) != 0) {
        out += "const ";
    }

    if ((quals & QUAL_VOLATILE) != 0) {
        out += "volatile ";
    }

    if ((quals & QUAL_RESTRICT) != 0) {
        out += "restrict ";
    }

    if ((quals & QUAL_ATOMIC) != 0) {
        out += "_Atomic ";
    }

    return out;
}

/** Describe a return type list as `(int, struct Error)`. */
std::string describe_results(const SemType *type) {
    std::string out = "(";

    for (size_t i = 0; i < type->results.size(); i++) {
        out += (i > 0 ? ", " : "") + describe_type(type->results[i]);
    }

    return out + ")";
}

/** Describe a function type as `result (params)`. */
std::string describe_function(const SemType *type) {
    std::string out = describe_type(type->base) + " (";

    for (size_t i = 0; i < type->params.size(); i++) {
        out += (i > 0 ? ", " : "") + describe_type(type->params[i]);
    }

    if (type->variadic) {
        out += type->params.empty() ? "..." : ", ...";
    } else if (type->params.empty()) {
        out += "void";
    }

    return out + ")";
}

/** Describe a tag type as `struct Name`, or a trait's placeholder as `Self`. */
std::string describe_tag(const SemType *type) {
    const TagInfo &tag = *type->tag;

    if (tag.is_trait_self) {
        return "Self";
    }

    return std::string(tag_keyword(tag.kind)) + " " + (tag.name.empty() ? "<anonymous>" : tag.name);
}

bool function_types_match(const SemType *a, const SemType *b, const TagInfo *placeholder, const TagInfo *target);
bool results_types_match(const SemType *a, const SemType *b, const TagInfo *placeholder, const TagInfo *target);

/** Trait-signature equality; `top_level` ignores the type's own qualifiers, as C does for parameters and results. */
bool trait_types_match(const SemType *a, const SemType *b, const TagInfo *placeholder, const TagInfo *target,
                       bool top_level) {
    if (a->kind == SemKind::Unknown || b->kind == SemKind::Unknown) {
        return true;
    }

    if (a->kind != b->kind || (!top_level && a->quals != b->quals)) {
        return false;
    }

    switch (a->kind) {
    case SemKind::Unknown:
    case SemKind::Nullptr:
        return true;
    case SemKind::Builtin:
        return a->builtin == b->builtin;
    case SemKind::Pointer:
    case SemKind::Array:
        return trait_types_match(a->base, b->base, placeholder, target, false);
    case SemKind::Function:
        return function_types_match(a, b, placeholder, target);
    case SemKind::Tag:
        return a->tag == b->tag || (a->tag == placeholder && b->tag == target);
    case SemKind::Results:
        return results_types_match(a, b, placeholder, target);
    }

    return false;
}

/** Variadic-ness, parameter count, result and each parameter, each compared ignoring its top-level qualifiers. */
bool function_types_match(const SemType *a, const SemType *b, const TagInfo *placeholder, const TagInfo *target) {
    if (a->variadic != b->variadic || a->params.size() != b->params.size()) {
        return false;
    }

    if (!trait_types_match(a->base, b->base, placeholder, target, true)) {
        return false;
    }

    for (size_t i = 0; i < a->params.size(); i++) {
        if (!trait_types_match(a->params[i], b->params[i], placeholder, target, true)) {
            return false;
        }
    }

    return true;
}

/** The same number of elements, each compared ignoring its top-level qualifiers (spec 6.2). */
bool results_types_match(const SemType *a, const SemType *b, const TagInfo *placeholder, const TagInfo *target) {
    if (a->results.size() != b->results.size()) {
        return false;
    }

    for (size_t i = 0; i < a->results.size(); i++) {
        if (!trait_types_match(a->results[i], b->results[i], placeholder, target, true)) {
            return false;
        }
    }

    return true;
}

} // namespace

/** Store a type in the arena. */
const SemType *TypeTable::make(SemType type) {
    _types.push_back(std::move(type));

    return &_types.back();
}

/** Store a new TagInfo in the arena. */
TagInfo &TypeTable::make_tag(TagKind kind, std::string name, const TagDecl *def) {
    TagInfo info;
    info.kind = kind;
    info.name = std::move(name);
    info.def = def;
    _tags.push_back(std::move(info));

    return _tags.back();
}

/** The unknown type, made on first use. */
const SemType *TypeTable::unknown() {
    if (_unknown == nullptr) {
        _unknown = make(SemType{});
    }

    return _unknown;
}

/** The unqualified type of a builtin, made on first use. */
const SemType *TypeTable::builtin(BuiltinKind kind) {
    auto it = _builtins.find(kind);

    if (it != _builtins.end()) {
        return it->second;
    }

    SemType type;
    type.kind = SemKind::Builtin;
    type.builtin = kind;

    return _builtins[kind] = make(std::move(type));
}

/** The type of `nullptr`, made on first use. */
const SemType *TypeTable::nullptr_type() {
    if (_nullptr == nullptr) {
        SemType type;
        type.kind = SemKind::Nullptr;
        _nullptr = make(std::move(type));
    }

    return _nullptr;
}

/** `type` with `quals` added; unknown stays unqualified. */
const SemType *TypeTable::with_quals(const SemType *type, uint8_t quals) {
    if (quals == 0 || type->kind == SemKind::Unknown) {
        return type;
    }

    SemType copy = *type;
    copy.quals = static_cast<uint8_t>(copy.quals | quals);

    return make(std::move(copy));
}

/** `type` without top-level qualifiers. */
const SemType *TypeTable::without_quals(const SemType *type) {
    if (type->quals == 0) {
        return type;
    }

    SemType copy = *type;
    copy.quals = 0;

    return make(std::move(copy));
}

/** A pointer to `pointee`. */
const SemType *TypeTable::pointer_to(const SemType *pointee) {
    SemType type;
    type.kind = SemKind::Pointer;
    type.base = pointee;

    return make(std::move(type));
}

/** An array of `element`. */
const SemType *TypeTable::array_of(const SemType *element) {
    SemType type;
    type.kind = SemKind::Array;
    type.base = element;

    return make(std::move(type));
}

/** A function type. */
const SemType *TypeTable::function(const SemType *result, std::vector<const SemType *> params, bool variadic) {
    SemType type;
    type.kind = SemKind::Function;
    type.base = result;
    type.params = std::move(params);
    type.variadic = variadic;

    return make(std::move(type));
}

/** A return type list's result type (spec 6.2). */
const SemType *TypeTable::results(std::vector<const SemType *> elements) {
    SemType type;
    type.kind = SemKind::Results;
    type.results = std::move(elements);

    return make(std::move(type));
}

/** The type of a tag, one per TagInfo. */
const SemType *TypeTable::tag_type(TagInfo &tag) {
    auto it = _tag_types.find(&tag);

    if (it != _tag_types.end()) {
        return it->second;
    }

    SemType type;
    type.kind = SemKind::Tag;
    type.tag = &tag;

    return _tag_types[&tag] = make(std::move(type));
}

/** The TagInfo of a module-level tag symbol. */
TagInfo &TypeTable::tag_for_symbol(const Symbol &sym) {
    auto it = _symbol_tags.find(&sym);

    if (it != _symbol_tags.end()) {
        return *it->second;
    }

    TagInfo &tag = make_tag(sym.tag_kind, sym.name, sym.tag_def);
    tag.sym = &sym;
    _symbol_tags[&sym] = &tag;

    return tag;
}

/** The placeholder struct that `Self` lowers to in `trait`'s declarations; trait conformance maps it to the impl's struct. */
TagInfo &TypeTable::trait_self(const Symbol &trait) {
    auto it = _trait_selves.find(&trait);

    if (it != _trait_selves.end()) {
        return *it->second;
    }

    TagInfo &tag = make_tag(TagKind::Struct, "Self", nullptr);
    tag.is_trait_self = true;
    _trait_selves[&trait] = &tag;

    return tag;
}

/** The TagInfo of a block-scope or anonymous tag definition. */
TagInfo &TypeTable::tag_for_definition(const TagDecl &def) {
    auto it = _definition_tags.find(&def);

    if (it != _definition_tags.end()) {
        return *it->second;
    }

    TagInfo &tag = make_tag(def.kind, def.name.spelling(), &def);
    _definition_tags[&def] = &tag;

    return tag;
}

/** The TagInfo of a tag no Cove module declares, shared by kind and name. */
TagInfo &TypeTable::c_tag(TagKind kind, const std::string &name) {
    auto key = std::make_pair(kind, name);
    auto it = _c_tags.find(key);

    if (it != _c_tags.end()) {
        return *it->second;
    }

    TagInfo &tag = make_tag(kind, name, nullptr);
    _c_tags[key] = &tag;

    return tag;
}

/** Array-to-pointer and function-to-pointer decay. */
const SemType *TypeTable::decayed(const SemType *type) {
    if (type->kind == SemKind::Array || type->kind == SemKind::Function) {
        return pointer_to(type->kind == SemKind::Array ? type->base : type);
    }

    return type;
}

/** Integer promotion of an arithmetic type; unknown for anything else. */
const SemType *TypeTable::promoted(const SemType *type) {
    if (is_enum(type)) {
        return builtin(BuiltinKind::Int);
    }

    if (type->kind != SemKind::Builtin) {
        return unknown();
    }

    if (is_floating(type)) {
        return without_quals(type);
    }

    IntegerRank rank = integer_rank(type->builtin);

    if (rank == IntegerRank::NotInteger) {
        return unknown();
    }

    return rank < IntegerRank::Int ? builtin(BuiltinKind::Int) : builtin(type->builtin);
}

/** The usual arithmetic conversions; unknown if either side is not arithmetic. */
const SemType *TypeTable::common_arithmetic(const SemType *a, const SemType *b) {
    if (!is_arithmetic(a) || !is_arithmetic(b)) {
        return unknown();
    }

    if (is_floating(a) || is_floating(b)) {
        if (!is_floating(a)) {
            return builtin(b->builtin);
        }

        if (!is_floating(b)) {
            return builtin(a->builtin);
        }

        return builtin(float_rank(a->builtin) >= float_rank(b->builtin) ? a->builtin : b->builtin);
    }

    const SemType *left = promoted(a);
    const SemType *right = promoted(b);

    if (left->builtin == right->builtin) {
        return left;
    }

    IntegerRank left_rank = integer_rank(left->builtin);
    IntegerRank right_rank = integer_rank(right->builtin);
    bool left_unsigned = is_unsigned_builtin(left->builtin);
    bool right_unsigned = is_unsigned_builtin(right->builtin);

    if (left_unsigned == right_unsigned) {
        return left_rank >= right_rank ? left : right;
    }

    const SemType *unsigned_type = left_unsigned ? left : right;
    const SemType *signed_type = left_unsigned ? right : left;
    IntegerRank unsigned_rank = left_unsigned ? left_rank : right_rank;
    IntegerRank signed_rank = left_unsigned ? right_rank : left_rank;

    // On LP64 targets a signed type of higher rank represents every value of the unsigned one.
    return unsigned_rank >= signed_rank ? unsigned_type : signed_type;
}

/** How a type is shown in diagnostics. */
std::string describe_type(const SemType *type) {
    switch (type->kind) {
    case SemKind::Unknown:
        return "<unknown>";
    case SemKind::Builtin:
        return qualifier_prefix(type->quals) + std::string(builtin_spelling(type->builtin));
    case SemKind::Nullptr:
        return "nullptr_t";
    case SemKind::Pointer: {
        std::string quals = qualifier_prefix(type->quals);

        if (!quals.empty()) {
            quals.pop_back();
        }

        return describe_type(type->base) + " *" + quals;
    }
    case SemKind::Array:
        return describe_type(type->base) + "[]";
    case SemKind::Function:
        return describe_function(type);
    case SemKind::Tag:
        return qualifier_prefix(type->quals) + describe_tag(type);
    case SemKind::Results:
        return describe_results(type);
    }

    return "<unknown>";
}

/** True for `void`. */
bool is_void(const SemType *type) {
    return type->kind == SemKind::Builtin && type->builtin == BuiltinKind::Void;
}

/** True for integer builtins (including `bool` and `char`) and enums. */
bool is_integer(const SemType *type) {
    if (is_enum(type)) {
        return true;
    }

    return type->kind == SemKind::Builtin && integer_rank(type->builtin) != IntegerRank::NotInteger;
}

/** True for integer and real floating types. */
bool is_arithmetic(const SemType *type) {
    return is_integer(type) || is_floating(type);
}

/** True for struct and union types. */
bool is_record(const SemType *type) {
    return type->kind == SemKind::Tag && type->tag->kind != TagKind::Enum;
}

/** The struct a `compose` field of type `type` promotes from: an unqualified struct with a definition; else null. */
TagInfo *composable_struct(const SemType *type) {
    bool is_struct = type->kind == SemKind::Tag && type->tag->kind == TagKind::Struct;

    return is_struct && type->quals == 0 && type->tag->def != nullptr ? type->tag : nullptr;
}

bool matches_trait_type(const SemType *trait, const SemType *impl, const TagInfo *self_placeholder,
                        const TagInfo *self_type) {
    return trait_types_match(trait, impl, self_placeholder, self_type, true);
}

bool results_match(const SemType *a, const SemType *b) {
    return trait_types_match(a, b, nullptr, nullptr, true);
}

/** Structural type equality ignoring top-level qualifiers; unknown equals nothing. */
bool same_type(const SemType *a, const SemType *b) {
    if (a->kind != b->kind || a->kind == SemKind::Unknown) {
        return false;
    }

    switch (a->kind) {
    case SemKind::Unknown:
    // Return type lists are compared with results_match.
    case SemKind::Results:
        return false;
    case SemKind::Builtin:
        return a->builtin == b->builtin;
    case SemKind::Nullptr:
        return true;
    case SemKind::Pointer:
    case SemKind::Array:
    case SemKind::Function:
        return same_type(a->base, b->base);
    case SemKind::Tag:
        return a->tag == b->tag;
    }

    return false;
}

} // namespace cove
