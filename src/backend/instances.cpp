// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "backend/instances.h"

#include <algorithm>

#include "backend/c_printer.h"
#include "program.h"
#include "sema/impls.h"
#include "support/diag.h"

namespace cove {

namespace {

Instances *active = nullptr;

/**
 * Type arguments as C spells them, which tell two copies or instances of one generic apart: a C tag that one module's
 * C file only declares and another's defines is one C type (spec 2.4), spelled alike, though two TagInfos.
 */
std::string spelled_arguments(const std::vector<const SemType *> &args) {
    std::string text;

    for (const SemType *arg : args) {
        text += c_type_spelling(arg) + ";";
    }

    return text;
}

/**
 * The part of the C name of `generic`'s copy for `functions` (FunctionCopy::functions) after its usual name: `__fn__`
 * and the function's C name, or `__fn__` alone, for each `inline` parameter in order; empty when no entry names a
 * function, as the shared copy has none (spec 8.5).
 */
std::string function_suffix(const Symbol &generic, const std::vector<std::string> &functions) {
    std::string suffix;
    bool named = false;

    const std::vector<Param> &params = generic.definition->type->params;

    for (size_t i = 0; i < functions.size() && i < params.size(); i++) {
        if (params[i].is_inline) {
            suffix += "__fn__" + functions[i];
            named = named || !functions[i].empty();
        }
    }

    return named ? suffix : "";
}

} // namespace

void set_active_instances(Instances *instances) {
    active = instances;
}

Instances &active_instances() {
    return *active;
}

Instances::Scope::Scope(Instances &instances, Substitution substitution, FunctionCopy copy)
    : _instances(instances), _saved(std::move(instances._substitution)),
      _saved_copy(std::move(instances._printed_copy)) {
    _instances._substitution = std::move(substitution);
    _instances._printed_copy = std::move(copy);
}

Instances::Scope::~Scope() {
    _instances._substitution = std::move(_saved);
    _instances._printed_copy = std::move(_saved_copy);
}

void Instances::start_module() {
    adapters.clear();
    declared_functions = 0;
    _functions.clear();
    _function_keys.clear();
    _impl_modules.clear();
    start_file();
}

void Instances::start_file() {
    _file_structs.clear();
    _file_seen.clear();
}

const std::vector<TagInfo *> &Instances::file_structs() const {
    return _file_structs;
}

const std::vector<FunctionCopy> &Instances::functions() const {
    return _functions;
}

const std::vector<TagInfo *> &Instances::structs() const {
    return _structs;
}

const std::vector<const Module *> &Instances::impl_modules() const {
    return _impl_modules;
}

std::string Instances::struct_name(const TagInfo &instance) {
    return copy_c_name(*instance.sym, instance.type_args);
}

/** `types`, type arguments as written, with the arguments of the copy or instance being printed put in. */
std::vector<const SemType *> Instances::substituted(const std::vector<const SemType *> &types) {
    std::vector<const SemType *> args;

    for (const SemType *arg : types) {
        args.push_back(_types.substitute(arg, _substitution));
    }

    return args;
}

/**
 * True if a copy's `args` nest at most MAX_TYPE_ARGUMENT_DEPTH levels; else report that instantiating `generic` never
 * ends. An instance is checked with its fields by endless_generic.
 */
bool Instances::fits(const std::vector<const SemType *> &args, const Symbol &generic) const {
    bool deep = std::ranges::any_of(args, nests_too_deep);

    if (deep) {
        error(generic.loc, endless_instantiation(generic));
    }

    return !deep;
}

/** The types endless_generic follows from `type`: its parts (type_parts), then for an instance its fields' types. */
std::vector<const SemType *> Instances::followed_types(const SemType *type) {
    std::vector<const SemType *> types = type_parts(type);
    bool instance = type->kind == SemKind::Tag && !type->tag->type_args.empty();
    const std::vector<Field> *fields = instance ? _types.instance_fields(*type->tag) : nullptr;

    for (size_t i = 0; fields != nullptr && i < fields->size(); i++) {
        types.push_back((*fields)[i].type);
    }

    return types;
}

/**
 * The generic spec 8.5's error names for the first instance whose arguments nest more than MAX_TYPE_ARGUMENT_DEPTH
 * levels among `type`, the `index`th of followed_types of the type before it on _endless_path, and what it follows,
 * followed depth-first, so that an instance growing through its fields is found in as many steps as it is deep
 * (endless_named); null when there is none.
 */
const Symbol *Instances::endless_generic(const SemType *type, size_t index) {
    // A type that leads to an instance too deep is walked again, for the path from this instance; one this walk met
    // before ends here, as the walk follows what it leads to once.
    if (_ends.contains(type) || !_endless_walked.insert(type).second) {
        return nullptr;
    }

    _endless_path.emplace_back(type, index);
    bool instance = type->kind == SemKind::Tag && !type->tag->type_args.empty();
    const Symbol *found =
        instance && std::ranges::any_of(type->tag->type_args, nests_too_deep) ? endless_named() : nullptr;
    std::vector<const SemType *> followed = found == nullptr ? followed_types(type) : std::vector<const SemType *>{};

    for (size_t i = 0; found == nullptr && i < followed.size(); i++) {
        found = endless_generic(followed[i], i);
    }

    _endless_path.pop_back();

    // A walk from the instance asked about that found none followed all its types lead to, so each ends.
    if (_endless_path.empty()) {
        for (auto walked = _endless_walked.begin(); found == nullptr && walked != _endless_walked.end(); ++walked) {
            _ends.insert(*walked);
        }

        _endless_walked.clear();
    }

    return found;
}

/** The generic spec 8.5's error names for the instances on _endless_path, the last too deep (endless_generic_of). */
const Symbol *Instances::endless_named() {
    std::vector<GenericCopy> chain;
    std::vector<size_t> at;

    for (size_t i = 0; i < _endless_path.size(); i++) {
        const SemType *type = _endless_path[i].first;

        if (type->kind == SemKind::Tag && !type->tag->type_args.empty()) {
            chain.push_back({type->tag->sym, type->tag->type_args});
            at.push_back(i);
        }
    }

    // From instance i with `args`, the types the path followed to instance i + 1, by their indexes.
    auto step = [&](size_t i, const std::vector<const SemType *> &args) {
        const SemType *type = _types.tag_type(_types.instance_tag(*chain[i].generic, args));

        for (size_t p = at[i] + 1; type != nullptr && p <= at[i + 1]; p++) {
            std::vector<const SemType *> followed = followed_types(type);
            type = _endless_path[p].second < followed.size() ? followed[_endless_path[p].second] : nullptr;
        }

        bool reached = type != nullptr && type->kind == SemKind::Tag && type->tag->sym == chain[i + 1].generic &&
                       !type->tag->type_args.empty();

        return reached ? std::optional(type->tag->type_args) : std::nullopt;
    };

    return endless_generic_of(_types, chain, step);
}

bool Instances::register_instance(TagInfo &instance) {
    auto [registered, is_new] = _registered.try_emplace(&instance, false);
    const Symbol *endless = is_new ? endless_generic(_types.tag_type(instance), 0) : nullptr;

    if (endless != nullptr) {
        error(endless->loc, endless_instantiation(*endless));
    }

    if (is_new && endless == nullptr) {
        registered->second = true;
        _structs.push_back(&instance);
        const Symbol &generic = *instance.sym;
        std::string what = "the instance '" + describe_type(_types.tag_type(instance)) + "'";
        _printed.claim(struct_name(instance), true,
                       {&generic, spelled_arguments(instance.type_args), what, generic.module, generic.loc});
    }

    if (registered->second && _file_seen.insert(&instance).second) {
        _file_structs.push_back(&instance);
    }

    return registered->second;
}

TagInfo &Instances::struct_instance(const NamePath &path) {
    return _types.instance_tag(*path.sym, substituted(path.type_arg_types));
}

void Instances::note_struct_types(const SemType *type) {
    if (type->kind == SemKind::Tag && !type->tag->type_args.empty()) {
        register_instance(*type->tag);
    }

    for (const SemType *part : type_parts(type)) {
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

    std::vector<const SemType *> args = substituted(path.rare->head_type_arg_types);
    std::vector<const SemType *> own = substituted(path.type_arg_types);
    args.insert(args.end(), own.begin(), own.end());

    return copy_name(*path.sym, std::move(args), nullptr, {});
}

CalledName Instances::called_name(const Expr &call, const Symbol *function, size_t skipped) {
    static const NamePath none;
    // An operator's `lhs` is an operand, not a callee, so an operator has no type arguments.
    const NamePath &name = call.kind == ExprKind::Call ? strip_parens(call.lhs)->name : none;

    if (call.called->bound_trait != nullptr) {
        auto [how, copied] = bound_callee(_impls, _types, call.called->receiver_type, *call.called->bound_trait,
                                          impl_method_name(call), name.type_arg_types, _substitution);

        return {how, how == BoundCallee::How::Function ? copy_name(*copied.function, copied.args, nullptr, {}) : ""};
    }

    if (function == nullptr || call.forwards_va) {
        return {.name = function != nullptr ? va_variant_name(*function) : ""};
    }

    bool by_name = call.kind == ExprKind::Call && call.called->method == nullptr;    // `f()` or `T::f()`
    std::vector<std::string> functions = called_functions(function, call, skipped);

    if (call.kind == ExprKind::Call && !function->is_generic()) {
        std::string printed = function_name(*function, call.always_inline);

        return {.name = by_name && printed == function->c_name ? "" : printed};
    }

    if (by_name && !call.always_inline && functions.empty()) {
        return {};
    }

    // Checking reported every use whose receiver does not decide the impl's parameters (spec 8.6).
    std::vector<const SemType *> args =
        substituted(by_name ? name.rare->head_type_arg_types
                            : impl_arguments(_impls, _types, *function->impl, call.called->receiver_type).value());
    std::vector<const SemType *> own = substituted(name.type_arg_types);
    args.insert(args.end(), own.begin(), own.end());

    return {.name = copy_name(*function, std::move(args), call.always_inline ? &call : nullptr, functions)};
}

std::vector<std::string> Instances::called_functions(const Symbol *callee, const Expr &call, size_t skipped) {
    bool generic = callee != nullptr && callee->kind == SymbolKind::Function && callee->is_generic();

    if (!generic || std::ranges::none_of(callee->definition->type->params, &Param::is_inline)) {
        return {};
    }

    const std::vector<Param> &params = callee->definition->type->params;
    std::vector<std::string> functions(params.size());

    for (size_t i = 0; i < call.args.size(); i++) {
        size_t at = skipped + call.argument_position(i);

        if (at < params.size() && params[at].is_inline) {
            functions[at] = function_named(call.args[i]);
        }
    }

    return functions;
}

/**
 * The C name of the function `arg` names, without parentheses and one `&`: a Cove function, a copy, registered, a C
 * function, or an `inline` parameter of the copy being printed bound to one; empty for anything else (spec 8.5).
 */
std::string Instances::function_named(const Expr *arg) {
    const Expr *named = strip_parens(arg);
    named = named->kind == ExprKind::Unary && named->op == "&" ? strip_parens(named->lhs) : named;

    if (named->kind != ExprKind::Name) {
        return "";
    }

    const NamePath &name = named->name;

    // A parameter of the copy being printed: the function its argument named, which only a copy for functions has.
    if (name.local.param != nullptr && !_printed_copy.functions.empty()) {
        const std::vector<Param> &params = _printed_copy.generic->definition->type->params;
        auto at = std::ranges::find(params, name.local.param, [](const Param &param) { return &param; });

        return _printed_copy.functions[static_cast<size_t>(at - params.begin())];
    }

    if (name.sym != nullptr && name.sym->kind == SymbolKind::Function) {
        bool copy = !name.type_arg_types.empty() || !name.rare->head_type_arg_types.empty();

        return copy ? name_text(name, false) : name.sym->c_name;
    }

    bool c_function = name.sym == nullptr && name.local == LocalRef{} && name.c_decl != nullptr &&
                      name.c_decl->kind == CKind::Function;

    return c_function ? name.segments.back().name : "";
}

/**
 * The C name of the copy of `generic` for `args`, registered, its impl's arguments first, or of its always-inline copy
 * when `inline_call`, the `[[inline]]` call it is the callee of, is given (spec 7.5); for a generic impl's function,
 * the function that hides it in the instance's own impls instead, whose module is noted in impl_modules (spec 8.6),
 * which an `[[inline]]` call cannot force unless it is generic. An impl function that is not generic, which an operator
 * or a bound calls, has its own name (function_name), its module noted too.
 */
std::string Instances::copy_name(const Symbol &generic, std::vector<const SemType *> args, const Expr *inline_call,
                                 std::vector<std::string> functions) {
    auto [copied, copied_args] = copied_function(_impls, _types, generic, args);
    bool hidden = copied != &generic;

    if (hidden && copied->is_generic()) {
        return copy_name(*copied, std::move(copied_args), inline_call, std::move(functions));
    }

    if (!copied->is_generic()) {
        if (hidden && inline_call != nullptr) {
            error(inline_call->loc, "cannot inline '" + callee_ident(inline_call).name + "()': a function of an impl on " +
                                        "one instance replaces it here (spec 7.5)");
            note(copied->loc, "the replacing '" + copied->name + "' is here");
        }

        if (std::ranges::find(_impl_modules, copied->module) == _impl_modules.end()) {
            _impl_modules.push_back(copied->module);
        }

        return function_name(*copied, inline_call != nullptr);
    }

    bool always = inline_call != nullptr;
    std::string ordinary = copy_c_name(generic, args);
    std::string suffix = function_suffix(generic, functions);
    std::string name = ordinary + suffix + (always ? ALWAYS_INLINE_SUFFIX : "");

    // The shared copy has no functions, so its key and name are those of a generic without `inline` parameters.
    if (suffix.empty()) {
        functions.clear();
    }

    if (_function_keys.insert({&generic, args, functions, always}).second && fits(args, generic)) {
        _functions.push_back(FunctionCopy{&generic, args, name, always, functions, ordinary});
        claim_copy(generic, args, name);

        for (const SemType *arg : args) {
            note_struct_types(arg);
        }

        // An always-inline copy or one for functions tests its ordinary copy's hook, by that copy's type (spec 7.9).
        if ((always || !suffix.empty()) && mocks.functions.contains(&generic)) {
            (void)copy_name(generic, args, nullptr, {});
        }
    }

    return name;
}

/** Claim the C name of a new copy of `generic` for `args`, and that of its results struct if it has one (spec 3.6). */
void Instances::claim_copy(const Symbol &generic, const std::vector<const SemType *> &args, const std::string &name) {
    std::string what;

    for (const SemType *arg : args) {
        what += (what.empty() ? "" : ", ") + describe_type(arg);
    }

    std::string copy = "the copy '" + generic.name + "<" + what + ">'";
    PrintedName printed{&generic, spelled_arguments(args), copy, generic.module, generic.loc};
    _printed.claim(name, false, printed);

    if (generic.decl->group->base->kind == TypeKind::Results) {
        printed.what = "the results struct of " + printed.what;
        _printed.claim(name + "__ret", true, printed);
    }
}

const FunctionCopy &Instances::printed_copy() const {
    return _printed_copy;
}

const SemType *Instances::substituted(const SemType *type) {
    return _types.substitute(type, _substitution);
}

const SemType *Instances::copy_impl_type(const ImplDecl &impl) {
    return substituted(impl_type(_types, impl));
}

std::string Instances::spelled_type(const SemType *type) {
    const SemType *spelled = _types.without_quals(substituted(type));
    note_struct_types(spelled);

    return c_type_spelling(spelled);
}

bool Instances::promotes(const SemType *type) {
    const SemType *own = _types.without_quals(substituted(type));

    return is_integer(own) && _types.promoted(own) != own;
}

std::string Instances::type_parameter_text(const TypeParam &param) {
    const SemType *argument = type_argument(param);

    // A file that spells an instance argument defines it (spec 8.5).
    if (argument != nullptr) {
        note_struct_types(argument);
    }

    return argument != nullptr ? c_type_spelling(argument) : param.name.name;
}

const SemType *Instances::type_argument(const TypeParam &param) {
    auto bound = _substitution.find(&param);

    return bound != _substitution.end() ? bound->second : nullptr;
}

} // namespace cove
