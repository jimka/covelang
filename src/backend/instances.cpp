#include "backend/instances.h"

#include <algorithm>
#include <array>

#include "support/diag.h"

namespace cove {

namespace {

/**
 * The most levels of pointers, function types and instances a type argument may nest. A generic that calls itself
 * with a growing argument (`grow<T *>` inside `grow<T>`) would print copies for ever; this ends it after 32 copies.
 * It is far beyond a type written by hand (`char ****` is 5 levels, `List<List<Pair<int, int>>>` is 3).
 */
constexpr size_t MAX_TYPE_ARGUMENT_DEPTH = 32;

Instances *active = nullptr;

/** The types `type` is made of: an instance's arguments, else a function's parameters, then any pointee or result. */
std::vector<const SemType *> parts(const SemType *type) {
    std::vector<const SemType *> parts = type->kind == SemKind::Tag ? type->tag->type_args : type->params;

    if (type->base != nullptr) {
        parts.push_back(type->base);
    }

    return parts;
}

/** How deeply `type` nests pointers, function types and instances. */
size_t nesting(const SemType *type) {
    size_t deepest = 0;

    for (const SemType *part : parts(type)) {
        deepest = std::max(deepest, nesting(part));
    }

    bool adds_level = type->kind == SemKind::Pointer || type->kind == SemKind::Function ||
                      (type->kind == SemKind::Tag && !type->tag->type_args.empty());

    return deepest + (adds_level ? 1 : 0);
}

/** `text` without its leading `struct `, `union ` or `enum `. */
std::string without_keyword(const std::string &text) {
    for (std::string_view keyword : {"struct ", "union ", "enum "}) {
        if (text.starts_with(keyword)) {
            return text.substr(keyword.size());
        }
    }

    return text;
}

/** The C spelling of a tag type: `struct main__Vec2`, or a C tag as its header names it: `struct tm`, `div_t`. */
std::string tag_spelling(const TagInfo &tag) {
    if (!tag.type_args.empty()) {
        return "struct " + Instances::struct_name(tag);
    }

    // A C struct is spelled as its header names it, also when an impl gave it a symbol (spec 8.5).
    return tag.sym == nullptr || tag.sym->is_c_struct() ? tag.name
                                                        : std::string(tag_keyword(tag.kind)) + " " + tag.sym->c_name;
}

/** Each of `types` as `form` makes it text, joined by `separator`. */
template <typename Form>
std::string joined(const std::vector<const SemType *> &types, const std::string &separator, Form form) {
    std::string text;

    for (const SemType *type : types) {
        text += (text.empty() ? "" : separator) + form(type);
    }

    return text;
}

/** The qualifiers in `quals` as words joined with `_`: `const_volatile`. */
std::string qualifier_words(uint8_t quals) {
    constexpr std::array<std::pair<uint8_t, std::string_view>, 4> WORDS = {{
        {QUAL_CONST, "const"}, {QUAL_VOLATILE, "volatile"}, {QUAL_RESTRICT, "restrict"}, {QUAL_ATOMIC, "atomic"},
    }};
    std::string words;

    for (const auto &[bit, word] : WORDS) {
        words += (quals & bit) != 0 ? std::string(words.empty() ? "" : "_") + std::string(word) : "";
    }

    return words;
}

/**
 * The mangled form of a type in a C name (spec 8.5): `unsigned_long`, `const_char_ptr`, `char_ptr_const`, `main__Vec2`,
 * `_IO_FILE`, `fn_int_to_int_end_ptr`. A function's parameters are joined by `_and_`, which keeps `(long, long)` apart
 * from `(long long)`, and its form ends in `_end`, so a `_ptr` after it applies to the function, not to its result.
 * Type checking lets no other kind of type be an argument.
 */
std::string mangled(const SemType *type) {
    std::string words = qualifier_words(type->quals);

    if (type->kind == SemKind::Pointer) {
        return mangled(type->base) + "_ptr" + (words.empty() ? "" : "_" + words);
    }

    std::string form = type->kind == SemKind::Tag ? without_keyword(tag_spelling(*type->tag))
                                                  : std::string(builtin_spelling(type->builtin));
    std::ranges::replace(form, ' ', '_');

    if (type->kind == SemKind::Function) {
        std::string params = joined(type->params, "_and_", mangled);
        params = (params.empty() ? "void" : params) + (type->variadic ? "_va" : "");
        form = "fn_" + params + "_to_" + mangled(type->base) + "_end";
    }

    return (words.empty() ? "" : words + "_") + form;
}

/**
 * A declaration of `inner` (empty for a type name) with semantic type `type`, as C spells it, built inside-out like
 * declarator_text. Type checking lets no array be an argument, so only pointers and functions wrap the name.
 */
std::string spelled(const SemType *type, const std::string &inner) {
    std::string quals = qualifiers_text(type->quals);

    if (type->kind == SemKind::Pointer) {
        std::string text = "*" + quals + inner;

        return spelled(type->base, type->base->kind == SemKind::Function ? "(" + text + ")" : text);
    }

    if (type->kind == SemKind::Function) {
        std::string params = joined(type->params, ", ", [](const SemType *param) { return spelled(param, ""); });
        params = params.empty() && !type->variadic ? "void" : params + (type->variadic ? ", ..." : "");

        return spelled(type->base, inner + "(" + params + ")");
    }

    std::string base =
        type->kind == SemKind::Tag ? tag_spelling(*type->tag) : std::string(builtin_spelling(type->builtin));

    return quals + base + (inner.empty() ? "" : " " + inner);
}

/** The C name of a copy or an instance of `generic` for `args`: its C name and each argument's mangled form. */
std::string copy_name(const Symbol &generic, const std::vector<const SemType *> &args) {
    return generic.c_name + "__" + joined(args, "__", mangled);
}

} // namespace

void set_active_instances(Instances *instances) {
    active = instances;
}

Instances &active_instances() {
    return *active;
}

Instances::Scope::Scope(Instances &instances, Substitution substitution)
    : _instances(instances), _saved(std::move(instances._substitution)) {
    _instances._substitution = std::move(substitution);
}

Instances::Scope::~Scope() {
    _instances._substitution = std::move(_saved);
}

void Instances::start_module() {
    _functions.clear();
    _function_keys.clear();
}

const std::vector<FunctionCopy> &Instances::functions() const {
    return _functions;
}

const std::vector<TagInfo *> &Instances::structs() const {
    return _structs;
}

std::string Instances::struct_name(const TagInfo &instance) {
    return copy_name(*instance.sym, instance.type_args);
}

/** The type arguments written on `path`, with the arguments of the copy or instance being printed put in. */
std::vector<const SemType *> Instances::substituted_args(const NamePath &path) {
    std::vector<const SemType *> args;

    for (const SemType *arg : path.type_arg_types) {
        args.push_back(_types.substitute(arg, _substitution));
    }

    return args;
}

/** True if `args` nest at most MAX_TYPE_ARGUMENT_DEPTH levels; else report that instantiating `generic` never ends. */
bool Instances::fits(const std::vector<const SemType *> &args, const Symbol &generic) const {
    bool deep = std::ranges::any_of(args, [](const SemType *arg) { return nesting(arg) > MAX_TYPE_ARGUMENT_DEPTH; });

    if (deep) {
        error(generic.loc, "instantiating '" + generic.name + "' does not end: its type arguments nest more than " +
                               std::to_string(MAX_TYPE_ARGUMENT_DEPTH) + " levels deep (spec 8.5)");
    }

    return !deep;
}

bool Instances::register_instance(TagInfo &instance) {
    auto [registered, is_new] = _registered.try_emplace(&instance, false);

    if (is_new && fits(instance.type_args, *instance.sym)) {
        registered->second = true;
        _structs.push_back(&instance);
    }

    return registered->second;
}

TagInfo &Instances::struct_instance(const NamePath &path) {
    return _types.instance_tag(*path.sym, substituted_args(path));
}

void Instances::note_struct_types(const SemType *type) {
    if (type->kind == SemKind::Tag && !type->tag->type_args.empty()) {
        register_instance(*type->tag);
    }

    for (const SemType *part : parts(type)) {
        note_struct_types(part);
    }
}

std::string Instances::name_text(const NamePath &path, bool as_type) {
    if (path.sym->kind == SymbolKind::Tag) {
        TagInfo &instance = struct_instance(path);
        register_instance(instance);
        std::string name = struct_name(instance);

        return as_type ? "struct " + name : name;
    }

    std::vector<const SemType *> args = substituted_args(path);
    std::string name = copy_name(*path.sym, args);

    if (_function_keys.insert({path.sym, args}).second && fits(args, *path.sym)) {
        _functions.push_back(FunctionCopy{path.sym, args, name});

        for (const SemType *arg : args) {
            note_struct_types(arg);
        }
    }

    return name;
}

std::string Instances::type_parameter_text(const TypeParam &param) {
    auto bound = _substitution.find(&param);

    if (bound == _substitution.end()) {
        return param.name.name;
    }

    const SemType *arg = bound->second;
    bool plain = arg->quals == 0 && (arg->kind == SemKind::Builtin || arg->kind == SemKind::Tag);

    return plain ? spelled(arg, "") : "typeof(" + spelled(arg, "") + ")";
}

} // namespace cove
