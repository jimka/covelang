#include "sema/types.h"

namespace cove {

namespace {

/** Integer conversion ranks, low to high. A signed type and its unsigned partner share a rank. */
enum class IntegerRank : uint8_t { Bool, Char, Short, Int, Long, LongLong, NotInteger };

/** Real floating types, low to high. */
enum class FloatRank : uint8_t { Float, Double, LongDouble, NotFloating };

/** The conversion rank of an integer builtin, or NotInteger. */
IntegerRank integer_rank(BuiltinKind kind) {
    if (kind == BuiltinKind::Bool) {
        return IntegerRank::Bool;
    }

    if (kind == BuiltinKind::Char || kind == BuiltinKind::SignedChar || kind == BuiltinKind::UnsignedChar) {
        return IntegerRank::Char;
    }

    if (kind == BuiltinKind::Short || kind == BuiltinKind::UnsignedShort) {
        return IntegerRank::Short;
    }

    if (kind == BuiltinKind::Int || kind == BuiltinKind::UnsignedInt) {
        return IntegerRank::Int;
    }

    if (kind == BuiltinKind::Long || kind == BuiltinKind::UnsignedLong) {
        return IntegerRank::Long;
    }

    if (kind == BuiltinKind::LongLong || kind == BuiltinKind::UnsignedLongLong) {
        return IntegerRank::LongLong;
    }

    return IntegerRank::NotInteger;
}

/** The rank of a real floating builtin, or NotFloating. */
FloatRank float_rank(BuiltinKind kind) {
    if (kind == BuiltinKind::Float) {
        return FloatRank::Float;
    }

    if (kind == BuiltinKind::Double) {
        return FloatRank::Double;
    }

    return kind == BuiltinKind::LongDouble ? FloatRank::LongDouble : FloatRank::NotFloating;
}

/** True for unsigned integer builtins and `bool`. */
bool is_unsigned_builtin(BuiltinKind kind) {
    return kind == BuiltinKind::Bool || kind == BuiltinKind::UnsignedChar || kind == BuiltinKind::UnsignedShort ||
           kind == BuiltinKind::UnsignedInt || kind == BuiltinKind::UnsignedLong ||
           kind == BuiltinKind::UnsignedLongLong;
}

/** True for enum types. */
bool is_enum(const SemType *type) {
    return type->kind == SemKind::Tag && type->tag->kind == TagKind::Enum;
}

/** True for real floating builtins. */
bool is_floating(const SemType *type) {
    return type->kind == SemKind::Builtin && float_rank(type->builtin) != FloatRank::NotFloating;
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
    case SemKind::Param:
        return a->param == b->param;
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

/** Store a type in the arena, once per structure, so equal types are the same pointer (instances are keyed by it). */
const SemType *TypeTable::make(SemType type) {
    auto key = std::make_tuple(type.kind, type.quals, type.builtin, type.base, type.params, type.variadic, type.tag,
                               type.results, type.param);
    const SemType *&made = _interned[key];

    if (made == nullptr) {
        _types.push_back(std::move(type));
        made = &_types.back();
    }

    return made;
}

/** Store a new TagInfo in the arena, named in messages as `struct name`, or `struct <anonymous>` if `name` is empty. */
TagInfo &TypeTable::make_tag(TagKind kind, const std::string &name, const TagDecl *def) {
    TagInfo info;
    info.kind = kind;
    info.name = std::string(tag_keyword(kind)) + " " + (name.empty() ? "<anonymous>" : name);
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

const SemType *TypeTable::derived(SemKind kind, const SemType *base) {
    SemType type;
    type.kind = kind;
    type.base = base;

    return make(std::move(type));
}

/** A pointer to `pointee`. */
const SemType *TypeTable::pointer_to(const SemType *pointee) {
    return derived(SemKind::Pointer, pointee);
}

/** An array of `element`. */
const SemType *TypeTable::array_of(const SemType *element) {
    return derived(SemKind::Array, element);
}

/**
 * A function type. The qualifiers of its result and of each parameter are not part of it (C23 6.7.6.3), so equal types
 * intern as one.
 */
const SemType *TypeTable::function(const SemType *result, std::vector<const SemType *> params, bool variadic) {
    for (const SemType *&param : params) {
        param = without_quals(param);
    }

    SemType type;
    type.kind = SemKind::Function;
    type.base = without_quals(result);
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
    if (tag.type == nullptr) {
        SemType type;
        type.kind = SemKind::Tag;
        type.tag = &tag;
        tag.type = make(std::move(type));
    }

    return tag.type;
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

/** The type of a type parameter, one per parameter. */
const SemType *TypeTable::type_param(const TypeParam &param) {
    SemType type;
    type.kind = SemKind::Param;
    type.param = &param;

    return make(std::move(type));
}

/** The instance of a generic struct, named in messages as `struct Pair<int, double>`. */
TagInfo &TypeTable::instance_tag(const Symbol &generic, std::vector<const SemType *> args) {
    TagInfo *&instance = _instances[{&generic, args}];

    if (instance == nullptr) {
        std::string described;

        for (const SemType *arg : args) {
            described += (described.empty() ? "" : ", ") + describe_type(arg);
        }

        instance = &make_tag(TagKind::Struct, generic.name + "<" + described + ">", generic.tag_def);
        instance->sym = &generic;
        instance->type_args = std::move(args);
    }

    return *instance;
}

const SemType *TypeTable::substitute(const SemType *type, const Substitution &substitution) {
    if (type->kind == SemKind::Param) {
        auto bound = substitution.find(type->param);

        return bound == substitution.end() ? type : with_quals(bound->second, type->quals);
    }

    // Types are interned by structure, so a copy with its parts substituted is the type they make.
    SemType copy = *type;
    copy.base = type->base != nullptr ? substitute(type->base, substitution) : nullptr;

    for (const SemType *&param : copy.params) {
        param = substitute(param, substitution);
    }

    if (type->kind == SemKind::Function) {
        return function(copy.base, std::move(copy.params), copy.variadic);
    }

    if (type->kind == SemKind::Tag && !type->tag->type_args.empty()) {
        std::vector<const SemType *> args;

        for (const SemType *arg : type->tag->type_args) {
            args.push_back(substitute(arg, substitution));
        }

        copy.tag = &instance_tag(*type->tag->sym, std::move(args));
    }

    return make(std::move(copy));
}

const std::vector<Field> *TypeTable::instance_fields(TagInfo &instance) {
    if (instance.fields_state != FieldsState::Built) {
        const TagInfo &generic = tag_for_symbol(*instance.sym);

        if (generic.fields_state != FieldsState::Built) {
            return nullptr;
        }

        Substitution substitution = bind_type_params(instance.def->type_params, instance.type_args);

        for (const Field &field : generic.fields) {
            instance.fields.push_back(Field{field.name, substitute(field.type, substitution), field.is_composed});
        }

        instance.fields_state = FieldsState::Built;
    }

    return &instance.fields;
}

/** The placeholder struct that `Self` lowers to in `trait`'s declarations; trait conformance maps it to the impl's struct. */
TagInfo &TypeTable::trait_self(const Symbol &trait) {
    auto it = _trait_selves.find(&trait);

    if (it != _trait_selves.end()) {
        return *it->second;
    }

    TagInfo &tag = make_tag(TagKind::Struct, "Self", nullptr);
    tag.name = "Self";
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

/** A new C tag with no name of its own; each call makes a distinct tag. */
TagInfo &TypeTable::anonymous_c_tag(TagKind kind, const std::string &typedef_name) {
    TagInfo &tag = make_tag(kind, "", nullptr);
    tag.name = typedef_name.empty() ? tag.name : typedef_name;

    return tag;
}

TagInfo *TypeTable::find_c_tag(TagKind kind, const std::string &name) const {
    auto it = _c_tags.find(std::make_pair(kind, name));

    return it == _c_tags.end() ? nullptr : it->second;
}

void TypeTable::attach_symbol(TagInfo &tag, const Symbol &sym) {
    tag.sym = &sym;
    _symbol_tags[&sym] = &tag;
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
        return qualifiers_text(type->quals) + std::string(builtin_spelling(type->builtin));
    case SemKind::Nullptr:
        return "nullptr_t";
    case SemKind::Pointer: {
        std::string quals = qualifiers_text(type->quals);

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
        return qualifiers_text(type->quals) + type->tag->name;
    case SemKind::Results:
        return describe_results(type);
    case SemKind::Param:
        return qualifiers_text(type->quals) + type->param->name.name;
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

    bool defined = is_struct && (type->tag->def != nullptr || type->tag->fields_state == FieldsState::Built);

    return defined && type->quals == 0 ? type->tag : nullptr;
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

    // Return type lists are compared with results_match.
    if (a->kind == SemKind::Results) {
        return false;
    }

    if (a->kind == SemKind::Builtin) {
        return a->builtin == b->builtin;
    }

    if (a->kind == SemKind::Tag) {
        return a->tag == b->tag;
    }

    if (a->kind == SemKind::Param) {
        return a->param == b->param;
    }

    return a->kind == SemKind::Nullptr || same_type(a->base, b->base);
}

Substitution bind_type_params(const std::vector<TypeParam> &params, const std::vector<const SemType *> &args) {
    Substitution substitution;

    for (size_t i = 0; i < params.size() && i < args.size(); i++) {
        substitution[&params[i]] = args[i];
    }

    return substitution;
}

} // namespace cove
