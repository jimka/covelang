// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "sema/impls.h"

#include <algorithm>
#include <array>
#include <iterator>
#include <ranges>

#include "program.h"
#include "sema/types.h"

namespace cove {

namespace {

/** The operator traits' operators (spec 8.8); each trait's first row gives its operator in messages. */
constexpr std::array<OperatorTrait, 10> OPERATORS{{
    {"==", "==", "Eq", "equals", "", "", true},       {"!=", "!=", "Eq", "equals", "!", "", true},
    {"<", ">", "Ord", "compare", "(", " < 0)", true}, {"<=", ">=", "Ord", "compare", "(", " <= 0)", true},
    {">", "<", "Ord", "compare", "(", " > 0)", true}, {">=", "<=", "Ord", "compare", "(", " >= 0)", true},
    {"+", "+", "Add", "add", "", "", false},          {"-", "", "Sub", "sub", "", "", false},
    {"*", "*", "Mul", "mul", "", "", false},          {"/", "", "Div", "div", "", "", false},
}};

/** The symbol of `type`'s own impls: a struct's tag symbol, else its entry in type_symbols; null if none. */
const Symbol *own_symbol(const ImplTable &table, const SemType *type) {
    if (type->kind == SemKind::Tag && type->tag->type_args.empty()) {
        return type->tag->sym;
    }

    auto found = table.type_symbols.find(type->plain);

    return found == table.type_symbols.end() ? nullptr : &found->second;
}

/** True if `type` holds a C tag that a C file only declares and the program defines more than once (spec 2.4). */
bool defined_twice(const SemType *type) {
    return (type->kind == SemKind::Tag && type->tag->c_definitions.size() > 1) ||
           std::ranges::any_of(type_parts(type), defined_twice);
}

/**
 * The symbol of the type of ImplTable::c_types that is `type` by another C file's declaration or definition of its tag
 * (same_type); null for none, or where `type` only declares the tag and may be one of two definitions.
 */
const Symbol *twin_symbol(const ImplTable &table, const SemType *type) {
    auto twin = std::ranges::find_if(table.c_types, [type](const auto &entry) {
        return entry.first != type->unqualified && same_type(entry.first, type);
    });

    return twin == table.c_types.end() || defined_twice(type) ? nullptr : twin->second;
}

/** Which declaration `tag` is, the same in every program: `p::Point`, or `struct node@./node.h:1` for a C tag. */
std::string tag_identity(const TagInfo &tag) {
    return tag.sym != nullptr && tag.sym->module != nullptr
               ? tag.sym->module->name + "::" + tag.sym->name
               : tag.name() + "@" + tag.c_place.file + ":" + std::to_string(tag.c_place.line);
}

/** The identity of each tag that `type` is or holds, each after an `@`. */
std::string tag_identities(const SemType *type) {
    std::string all = type->kind == SemKind::Tag ? "@" + tag_identity(*type->tag) : "";

    for (const SemType *part : type_parts(type)) {
        all += tag_identities(part);
    }

    return all;
}

/** The lane of the vector `type` or the element of the matrix `type`; null for any other type. */
const SemType *lane_type(const SemType *type) {
    return type->kind == SemKind::Vector ? type->base : type->kind == SemKind::Matrix ? type->base->base : nullptr;
}

/**
 * The symbol whose impls also apply to `type`, after its own (spec 3.4, 8.6): an instance's generic or a `float` or
 * `double` vector or matrix type's family; null for none. A family's own type has an unbounded lane, so no family
 * shares with itself.
 */
const Symbol *shared_symbol(const ImplTable &table, const SemType *type) {
    const SemType *lane = lane_type(type);
    auto family = lane != nullptr && is_float_or_double(lane) ? table.families.find(family_key(type))
                                                              : table.families.end();

    return type->kind == SemKind::Tag && !type->tag->type_args.empty() ? type->tag->sym
           : family != table.families.end()                            ? &family->second.symbol
                                                                       : nullptr;
}

/** The entry of `owner`, which may be null; null if it has no impls. */
const TypeFunctions *owned(const ImplTable &table, const Symbol *owner) {
    auto found = table.by_owner.find(owner);

    return found != table.by_owner.end() ? &found->second : nullptr;
}

/** The entry of the generic or family of `impl`'s type, whose functions `impl`'s may hide (spec 8.6); or null. */
const TypeFunctions *shared_of(const ImplTable &table, const ImplInfo &impl) {
    return impl.type->type != nullptr ? owned(table, shared_symbol(table, impl.type->type)) : nullptr;
}

/** The function named `name` in `functions`, or null. */
Symbol *named(const std::unordered_map<std::string, Symbol *> &functions, const std::string &name) {
    auto found = functions.find(name);

    return found != functions.end() ? found->second : nullptr;
}

/**
 * Add to `own` the functions of `shared` that `own` does not hide (TypeFunctions): a trait entry `own` has takes the
 * shared entry's functions it lacks. An impl of `shared` is listed when its trait entry was taken whole or one of its
 * functions survives.
 */
void add_unhidden(TypeFunctions &own, const TypeFunctions &shared) {
    own.methods.insert(shared.methods.begin(), shared.methods.end());  // insert keeps a name `own` has
    own.statics.insert(shared.statics.begin(), shared.statics.end());
    std::ranges::copy(shared.operators, std::back_inserter(own.operators));
    std::ranges::copy(shared.operators_from_right, std::back_inserter(own.operators_from_right));

    for (const TraitFunctions &trait : shared.traits) {
        auto mine = std::ranges::find(own.traits, trait.impl->trait,
                                      [](const TraitFunctions &entry) { return entry.impl->trait; });

        if (mine == own.traits.end()) {
            own.traits.push_back(trait);
        } else {
            mine->functions.insert(trait.functions.begin(), trait.functions.end());
        }
    }

    // After the trait entries are merged, which `whole` reads.
    for (const ImplInfo *impl : shared.impls) {
        bool whole = impl->trait != nullptr && own.implemented(*impl->trait)->impl == impl;
        auto survives = [&](const Symbol *function) { return counterpart(own, *function) == function; };
        bool gives = std::ranges::any_of(impl->defined | std::views::values, survives);

        if (whole || gives) {
            own.impls.push_back(impl);
        }
    }
}

/** True if `trait` is a trait of std::ops (spec 8.8). */
bool in_std_ops(const Symbol &trait) {
    return trait.kind == SymbolKind::Trait && trait.module != nullptr && trait.module->name == "std::ops";
}

} // namespace

bool brings_impls(const Module &target, const Module &impl_module) {
    return &target == &impl_module || std::ranges::count(target.reexports, &impl_module) > 0;
}

/** Spec 3.5: the impl's module is the current module, one it imports directly, or one such a module re-exports. */
bool impl_in_scope(const Module &from, const Module &impl_module) {
    auto imports_it = [&impl_module](const Import &import) {
        return import.target != nullptr && brings_impls(*import.target, impl_module);
    };

    return &from == &impl_module || std::any_of(from.imports.imports.begin(), from.imports.imports.end(), imports_it);
}

Symbol *ImplLookup::any() const {
    if (outcome == Outcome::Found) {
        return function;
    }

    return outcome == Outcome::Ambiguous ? candidates.front() : nullptr;
}

Symbol *TraitFunctions::find(const std::string &name) const {
    return named(functions, name);
}

const ImplInfo *TraitFunctions::scope_of(const std::string &name) const {
    const Symbol *function = find(name);

    return function != nullptr ? function->impl : impl;
}

std::optional<std::vector<const SemType *>> TraitFunctions::arguments(const ImplTable &table, TypeTable &types,
                                                                      const SemType *type) const {
    std::optional<std::vector<const SemType *>> args = impl_arguments(table, types, *impl, type);

    if (!args.has_value()) {
        return std::nullopt;
    }

    return types.substitute_all(impl->decl->trait.type_arg_types, bind_type_params(impl->decl->type_params, *args));
}

const TraitFunctions *TypeFunctions::implemented(const Symbol &trait) const {
    auto found = std::ranges::find(traits, &trait, [](const TraitFunctions &entry) { return entry.impl->trait; });

    return found != traits.end() ? &*found : nullptr;
}

std::vector<Symbol *> TypeFunctions::every_function() const {
    std::vector<Symbol *> all;

    for (const auto *functions : {&methods, &statics}) {
        std::ranges::copy(*functions | std::views::values, std::back_inserter(all));
    }

    for (const TraitFunctions &trait : traits) {
        std::ranges::copy(trait.functions | std::views::values, std::back_inserter(all));
    }

    return all;
}

void add_shared_functions(ImplTable &table, TypeTable &types) {
    std::vector<std::pair<TypeFunctions *, TypeFunctions>> twins;  // each with its twin's own functions, copied first

    for (auto &[owner, functions] : table.by_owner) {
        if (const TypeFunctions *twin = owned(table, twin_symbol(table, owner_type(types, *owner)))) {
            twins.emplace_back(&functions, *twin);
        }
    }

    for (auto &[functions, twin] : twins) {
        add_unhidden(*functions, twin);
    }

    // A generic or a family has no twin and no shared symbol, so the loop reads only entries it does not change.
    for (auto &[owner, functions] : table.by_owner) {
        if (const TypeFunctions *shared = owned(table, shared_symbol(table, owner_type(types, *owner)))) {
            add_unhidden(functions, *shared);
        }
    }
}

const TypeFunctions &functions_of(const ImplTable &table, const SemType *type) {
    static const TypeFunctions none;
    const TypeFunctions *found = type != nullptr ? owned(table, own_symbol(table, type)) : nullptr;

    for (auto *symbol : {twin_symbol, shared_symbol}) {
        found = found == nullptr && type != nullptr ? owned(table, symbol(table, type)) : found;
    }

    return found != nullptr ? *found : none;
}

Symbol *trait_function(const ImplTable &table, const SemType *type, const Symbol &trait, const std::string &name) {
    const TraitFunctions *implemented = functions_of(table, type).implemented(trait);

    return implemented != nullptr ? implemented->find(name) : nullptr;
}

/**
 * Spec 3.4 steps 3–4: an inherent function of the wanted kind in scope wins; otherwise exactly one trait in scope may
 * give one. A function that exists but is out of scope is reported back for the caller's hint, and an inherent one
 * still hides the traits' (spec 3.5).
 */
ImplLookup lookup_impl_function(const TypeFunctions &functions, const std::string &name, const Module &from,
                                ImplFunctionKind kind) {
    ImplLookup result;
    bool method = kind == ImplFunctionKind::Method;
    Symbol *function = named(method ? functions.methods : functions.statics, name);

    if (function != nullptr && impl_in_scope(from, *function->impl->module)) {
        result.outcome = ImplLookup::Outcome::Found;
        result.function = function;

        return result;
    }

    result.out_of_scope = function;

    for (const TraitFunctions &trait : functions.traits) {
        Symbol *candidate = trait.find(name);

        if (candidate == nullptr || candidate->decl->has_self != method) {
            continue;
        }

        if (impl_in_scope(from, *candidate->impl->module)) {
            result.candidates.push_back(candidate);
        } else if (result.out_of_scope == nullptr) {
            result.out_of_scope = candidate;
        }
    }

    if (result.candidates.size() == 1) {
        result.outcome = ImplLookup::Outcome::Found;
        result.function = result.candidates.front();
        result.candidates.clear();
    } else if (result.candidates.size() > 1) {
        result.outcome = ImplLookup::Outcome::Ambiguous;
    }

    return result;
}

Symbol *counterpart(const TypeFunctions &functions, const Symbol &function) {
    const Symbol *trait = function.impl->trait;

    if (trait == nullptr) {
        return named(function.decl->has_self ? functions.methods : functions.statics, function.name);
    }

    const TraitFunctions *implemented = functions.implemented(*trait);

    return implemented != nullptr ? implemented->find(function.name) : nullptr;
}

const Symbol *hidden_function(const ImplTable &table, const Symbol &function) {
    if (function.impl->trait != nullptr) {
        const TraitFunctions *replaced = replaced_trait(table, *function.impl);

        return replaced != nullptr ? replaced->find(function.name) : nullptr;
    }

    const TypeFunctions *shared = shared_of(table, *function.impl);

    if (shared == nullptr) {
        return nullptr;
    }

    Symbol *method = named(shared->methods, function.name);

    return method != nullptr ? method : named(shared->statics, function.name);
}

const TraitFunctions *replaced_trait(const ImplTable &table, const ImplInfo &impl) {
    const TypeFunctions *shared = shared_of(table, impl);

    // An operator between two types stands beside the shared impls of its trait (spec 8.8).
    bool replaces = shared != nullptr && impl.trait != nullptr && impl.other == nullptr;

    return replaces ? shared->implemented(*impl.trait) : nullptr;
}

std::vector<const SemType *> owner_arguments(const ImplInfo &impl, const SemType *type) {
    if (impl.decl->type_params.empty() || type == nullptr) {
        return {};
    }

    const SemType *lane = lane_type(type);

    return type->kind == SemKind::Tag ? type->tag->type_args
           : lane != nullptr          ? std::vector{lane}
                                      : std::vector<const SemType *>{};
}

std::vector<const SemType *> decided_arguments(const ImplTable &table, TypeTable &types, const ImplInfo &impl,
                                               const SemType *type) {
    const std::vector<TypeParam> &params = impl.decl->type_params;
    std::vector<const SemType *> args = owner_arguments(impl, type);

    // An impl with no parameters after its struct's has nothing to decide. A question answered no by this gives the
    // reason of the parameter where deciding stopped.
    if (!args.empty() && args.size() < params.size()) {
        std::vector<std::string> why(params.size());
        args.resize(params.size());
        decide_by_bounds(table, types, params, args, nullptr, &why);

        if (size_t open = undecided_parameter(params, args); open < params.size()) {
            table.cut_off = why[open];
        }
    }

    return args;
}

std::optional<std::vector<const SemType *>> impl_arguments(const ImplTable &table, TypeTable &types,
                                                           const ImplInfo &impl, const SemType *type) {
    std::vector<const SemType *> args = decided_arguments(table, types, impl, type);

    return std::ranges::find(args, nullptr) == args.end() ? std::optional(std::move(args)) : std::nullopt;
}

const SemType *owner_type(TypeTable &types, const Symbol &owner) {
    return owner.type != nullptr ? owner.type : types.tag_type(types.tag_for_symbol(owner));
}

std::string family_key(const SemType *type) {
    std::string rows = type->kind == SemKind::Matrix ? "x" + std::to_string(type->base->lanes) : "";

    return "x" + std::to_string(type->lanes) + rows;
}

bool is_family(const Symbol &owner) {
    const SemType *lane = owner.type != nullptr ? lane_type(owner.type) : nullptr;

    return lane != nullptr && lane->kind == SemKind::Param;
}

std::vector<std::string> function_keys(const SemType *type, const std::string &name, ImplFunctionKind kind) {
    if (is_unknown(type)) {
        return {};
    }

    const SemType *lane = lane_type(type);
    std::string function = (kind == ImplFunctionKind::Method ? "." : "::") + name;
    std::string text = describe_type(type->unqualified);
    bool own = type->kind == SemKind::Tag && type->tag->type_args.empty();
    std::vector<std::string> keys{(own ? tag_identity(*type->tag) : text + tag_identities(type)) + function};

    if (type->kind == SemKind::Tag && !own) {
        keys.push_back(tag_identity(*type->tag) + function);  // the generic's
    } else if (lane != nullptr && is_float_or_double(lane)) {
        keys.push_back("T" + text.substr(text.find('<')) + function);  // as describe_type gives a family's own type
    }

    return keys;
}

const SemType *owner_instance(TypeTable &types, const Symbol &owner, const std::vector<const SemType *> &args) {
    if (args.empty() || (owner.type != nullptr && !is_family(owner))) {
        return owner_type(types, owner);
    }

    // An impl's parameters after the struct's, which its bounds decide, are none of the instance's (spec 8.6).
    auto own = [&] { return std::vector(args.begin(), args.begin() + std::ssize(*owner.type_params())); };

    return is_family(owner) ? types.substitute(owner.type, {{lane_type(owner.type)->param, args[0]}})
                            : types.tag_type(types.instance_tag(owner, own()));
}

const SemType *impl_type(TypeTable &types, const ImplDecl &impl) {
    std::vector<const SemType *> params;

    for (const TypeParam &param : impl.type_params) {
        params.push_back(types.type_param(param));
    }

    return owner_instance(types, *impl.type_sym, params);
}

CopiedFunction copied_function(const ImplTable &table, TypeTable &types, const Symbol &generic,
                               std::vector<const SemType *> args) {
    const std::vector<TypeParam> *head = generic.impl_type_params();
    auto own = args.begin() + static_cast<std::ptrdiff_t>(head != nullptr ? head->size() : 0);
    const SemType *instance =
        head != nullptr ? owner_instance(types, *generic.impl->type, {args.begin(), own}) : nullptr;
    const Symbol *hider = instance != nullptr ? counterpart(functions_of(table, instance), generic) : nullptr;

    return hider != nullptr && hider != &generic ? CopiedFunction{hider, {own, args.end()}}
                                                 : CopiedFunction{&generic, std::move(args)};
}

const OperatorTrait *find_operator(std::string_view op) {
    auto row = std::ranges::find(OPERATORS, op, &OperatorTrait::op);

    return row != OPERATORS.end() ? &*row : nullptr;
}

const OperatorTrait *find_operator_trait(const Symbol &trait) {
    auto row = std::ranges::find(OPERATORS, std::string_view(trait.name), &OperatorTrait::trait);

    return in_std_ops(trait) && row != OPERATORS.end() ? &*row : nullptr;
}

std::string operator_only(const TypeFunctions &functions, const Symbol *trait, const std::string &function) {
    auto found = std::ranges::find_if(functions.operators, [&](const ImplInfo *impl) {
        return impl->trait == trait || impl->defined.contains(function);
    });

    return found == functions.operators.end() ? "" : ": its impl of '" + (*found)->trait->name + "' for two types " +
                                                     "serves the operator only, no bound and no call by name";
}

std::string why_lacking(const ImplTable &table, const SemType *type, const Symbol *trait) {
    if (is_std(trait, "std::hash", "Hash") && is_arithmetic(type) && !is_integer(type) && !is_complex(type)) {
        return ": a floating-point type has no hash, as 0.0 equals -0.0, whose bits differ, and a NaN does not equal "
               "itself; use an integer, such as a price in cents, or, without NaN keys, a map or set of 'std::ordered'";
    }

    return trait != nullptr && is_float_trait(*trait) ? ": only 'float' and 'double', unqualified, satisfy it"
                                                      : operator_only(functions_of(table, type), trait);
}

bool is_float_trait(const Symbol &trait) {
    return in_std_ops(trait) && trait.name == "Float";
}

bool is_key_trait(const Symbol &trait) {
    return in_std_ops(trait) && trait.name == "Key";
}

bool callable_on_bound(const Symbol &trait) {
    const OperatorTrait *row = find_operator_trait(trait);

    return row == nullptr || row->trait == "Ord";
}

const Decl *bound_function(const NamePath &bound, const std::string &name) {
    return bound.to.sym() != nullptr ? find_trait_function(*bound.to.sym()->trait_def, name) : nullptr;
}

/**
 * Spec 8.8: `Float` unqualified `float`, `double` and a type parameter bounded by it; `Eq` arithmetic types and
 * pointers, `Ord` also but no function pointers or complex types, the others arithmetic types but enums, and
 * vectors. Vectors meet neither `Eq` nor `Ord`, since their `==` gives one `bool` and `<` a lane mask (spec 7.11).
 */
bool satisfies_intrinsically(const SemType *type, const Symbol &trait) {
    const OperatorTrait *row = find_operator_trait(trait);
    bool pointer = type->kind == SemKind::Pointer;
    bool arithmetic = (is_arithmetic(type) && type->kind != SemKind::Tag) || type->kind == SemKind::Vector;  // no enum

    if (is_float_trait(trait)) {
        return type->quals == 0 && is_float_or_double(type);
    }

    // C has no `<` on function pointers or complex numbers.
    if (row != nullptr && row->trait == "Ord") {
        return (is_arithmetic(type) && !is_complex(type)) || (pointer && type->base->kind != SemKind::Function);
    }

    return row != nullptr && (row->trait == "Eq" ? is_arithmetic(type) || pointer : arithmetic);
}

/**
 * Start answering whether `type` implements `trait`, for answer_question: false, the cut-off recorded, when that is
 * being answered, when MAX_OPEN_QUESTIONS are, as a chain of decided types may be finite but too long to follow, or
 * while a cut-off fails every question in progress (spec 8.6).
 */
static bool start_answering(const ImplTable &table, const SemType *type, const Symbol &trait) {
    auto question = [&] { return "whether '" + describe_type(type) + "' implements trait '" + trait.name + "'"; };

    if (table.failing.empty() && table.answering.size() < MAX_OPEN_QUESTIONS &&
        table.answering.insert({type, &trait}).second) {
        table.highest = std::max(table.highest, table.answering.size());

        return true;
    }

    if (table.failing.empty()) {
        table.failing = table.answering.size() == MAX_OPEN_QUESTIONS
                            ? "answering " + question() + " needs more than " + std::to_string(MAX_OPEN_QUESTIONS) +
                                  " such questions at once"
                            : question() + " depends on itself";
    }

    table.cut_offs++;
    table.cut_off = table.failing;

    return false;
}

/**
 * `answer`'s answer to whether `type` implements `trait`, with that question in progress (answering): no where it is
 * cut off, or where a cut-off within fails every question in progress, which leaves its reason in cut_off; the last
 * question in progress to end ends the failing (spec 8.6).
 */
template <typename Answer>
static bool answer_question(const ImplTable &table, const SemType *type, const Symbol &trait, Answer answer) {
    if (!start_answering(table, type, trait)) {
        return false;
    }

    bool yes = answer();
    table.answering.erase({type, &trait});
    bool failed = !table.failing.empty();
    table.cut_off = failed ? table.failing : table.cut_off;

    if (table.answering.empty()) {
        table.failing.clear();
    }

    return yes && !failed;
}

/**
 * `compute`'s answer to `question`, kept when no cut-off touched it, and used again only where asking afresh would not
 * be cut off either: room for the questions it needs at once; after a cut-off no question starts until the questions
 * in progress end (failing).
 * A no leaves its reason in cut_off, a yes leaves cut_off as the caller had it (spec 8.6).
 */
template <typename Compute>
static ImplTable::Answer remembered(const ImplTable &table, const ImplTable::Question &question, Compute compute) {
    auto found = table.answers.find(question);
    size_t open = table.answering.size();
    size_t prior = table.highest;
    ImplTable::Answer answer;

    if (found != table.answers.end() && open + found->second.depth <= MAX_OPEN_QUESTIONS) {
        answer = found->second;
    } else {
        size_t cut_offs = table.cut_offs;
        table.highest = open;
        std::string outer = std::exchange(table.cut_off, "");
        answer = compute();
        answer.depth = table.highest - open;
        answer.cut_off = std::exchange(table.cut_off, std::move(outer));

        if (table.cut_offs == cut_offs) {
            table.answers.emplace(question, answer);
        }
    }

    table.highest = std::max(prior, open + answer.depth);

    if (!answer.yes) {
        table.cut_off = answer.cut_off;
    }

    return answer;
}

/**
 * `type`'s entry of `trait`, but for `Key` none when its impl's bounds fail (spec 8.8): implemented_arguments asks it
 * within its question on `type`, which a none makes its own key unless a cut-off fails that question (spec 8.6), and
 * satisfies and bound_callee ask it after that question's yes, when impl_applies' answer within it is remembered.
 */
static const TraitFunctions *applying_entry(const ImplTable &table, TypeTable &types, const SemType *type,
                                            const Symbol &trait) {
    const TraitFunctions *entry = functions_of(table, type).implemented(trait);

    return entry == nullptr || !is_key_trait(trait) || impl_applies(table, types, *entry->impl, type, nullptr) ? entry
                                                                                                             : nullptr;
}

std::optional<std::vector<const SemType *>> implemented_arguments(const ImplTable &table, TypeTable &types,
                                                                  const SemType *type, const Symbol &trait) {
    const SemType *unqualified = types.without_quals(type);

    if (unqualified->kind == SemKind::Param) {
        const std::vector<NamePath> &bounds = unqualified->param->bounds;
        auto bound = std::ranges::find_if(bounds, [&](const NamePath &path) { return path.to.sym() == &trait; });

        if (bound != bounds.end()) {
            return bound->type_arg_types;
        }

        return is_key_trait(trait) ? std::optional(std::vector{unqualified}) : std::nullopt;  // its own key (spec 8.8)
    }

    ImplTable::Answer answer = remembered(table, {unqualified, &trait, nullptr}, [&] {
        ImplTable::Answer computed;
        computed.yes = is_key_trait(trait);  // its own key (spec 8.8)
        computed.arguments = {unqualified};

        if (functions_of(table, unqualified).implemented(trait) != nullptr) {
            computed.yes = answer_question(table, unqualified, trait, [&] {
                const TraitFunctions *entry = applying_entry(table, types, unqualified, trait);
                std::optional<std::vector<const SemType *>> args =
                    entry != nullptr ? entry->arguments(table, types, unqualified) : computed.arguments;
                computed.arguments = args.value_or(std::vector<const SemType *>{});

                return args.has_value();
            });
        }

        return computed;
    });

    return answer.yes ? std::optional(std::move(answer.arguments)) : std::nullopt;
}

bool same_arguments(const std::vector<const SemType *> &a, const std::vector<const SemType *> &b) {
    return std::ranges::equal(a, b, [](const SemType *x, const SemType *y) {
        return is_unknown(x) || is_unknown(y) || (x->quals == y->quals && same_type(x, y));
    });
}

bool satisfies(const ImplTable &table, TypeTable &types, const SemType *type, const Symbol &trait,
               const std::vector<const SemType *> &args, std::unordered_set<const ImplInfo *> *used) {
    const SemType *unqualified = types.without_quals(type);

    // std::ops' traits take no arguments; `Float` wants the type unqualified.
    if (satisfies_intrinsically(is_float_trait(trait) ? type : unqualified, trait)) {
        return true;
    }

    if (is_float_trait(trait)) {
        return false;
    }

    std::optional<std::vector<const SemType *>> implemented = implemented_arguments(table, types, unqualified, trait);

    if (!implemented.has_value() || !same_arguments(*implemented, args)) {
        return false;
    }

    if (unqualified->kind == SemKind::Param) {
        return true;
    }

    const TraitFunctions *entry = applying_entry(table, types, unqualified, trait);

    // Only an own key of ops::Key gets this far with no impl (spec 8.8).
    if (entry == nullptr) {
        return true;
    }

    // A merged entry's functions may come from the generic's or family's impl, whose module the bound then uses.
    if (used != nullptr) {
        used->insert(entry->impl);

        for (const Symbol *function : entry->functions | std::views::values) {
            used->insert(function->impl);
        }
    }

    return answer_question(table, unqualified, trait,
                           [&] { return impl_applies(table, types, *entry->impl, unqualified, used); });
}

/**
 * True if `self`, the type parameter `receiver` with `substitution` put in, is its own key, its form in the bound
 * `trait`, `Key`, being its type, which no impl that applies gives it (spec 8.8).
 */
static bool is_own_key(const ImplTable &table, TypeTable &types, const SemType *receiver, const Symbol &trait,
                       const SemType *self, const Substitution &substitution) {
    const std::vector<NamePath> &bounds = types.without_quals(receiver)->param->bounds;
    auto bound = std::ranges::find_if(bounds, [&](const NamePath &path) { return path.to.sym() == &trait; });
    const TraitFunctions *entry = applying_entry(table, types, self, trait);
    std::optional<std::vector<const SemType *>> given =
        entry != nullptr ? entry->arguments(table, types, self) : std::nullopt;

    return bound != bounds.end() && !bound->type_arg_types.empty() &&
           types.without_quals(types.substitute(bound->type_arg_types.front(), substitution)) == self &&
           (!given.has_value() || given->empty() || types.without_quals(given->front()) != self);
}

BoundCallee bound_callee(const ImplTable &table, TypeTable &types, const SemType *receiver, const Symbol &trait,
                         const std::string &method, const std::vector<const SemType *> &args,
                         const Substitution &substitution) {
    const SemType *self = types.without_quals(types.substitute(receiver, substitution));
    bool own_key = is_key_trait(trait) && is_own_key(table, types, receiver, trait, self, substitution);

    if (own_key && method == "key") {
        return {BoundCallee::How::OwnKey, {}};
    }

    const Symbol *function = own_key ? trait_function(table, self, *trait.module->scope.find_own("Ord"), "compare")
                                     : trait_function(table, self, trait, method);
    auto all = function != nullptr ? impl_arguments(table, types, *function->impl, self) : std::nullopt;

    if (!all.has_value()) {
        return {};
    }

    std::ranges::copy(types.substitute_all(args, substitution), std::back_inserter(*all));

    return {BoundCallee::How::Function, copied_function(table, types, *function, std::move(*all))};
}

const Symbol *Callee::trait() const {
    return kind == Kind::Method ? sym->impl->trait : kind == Kind::Bound ? sym : nullptr;
}

/** True if the bounds of `impl`'s parameters hold for `type`, asked afresh; `used` as for satisfies (impl_applies). */
static bool bounds_hold(const ImplTable &table, TypeTable &types, const ImplInfo &impl, const SemType *type,
                        std::unordered_set<const ImplInfo *> *used) {
    const std::vector<TypeParam> &params = impl.decl->type_params;
    std::optional<std::vector<const SemType *>> args = impl_arguments(table, types, impl, type);

    if (!args.has_value()) {
        return false;
    }

    Substitution binding = bind_type_params(params, *args);

    for (const TypeParam &param : params) {
        const SemType *arg = types.substitute(types.type_param(param), binding);

        for (const NamePath &bound : param.bounds) {
            std::vector<const SemType *> required = types.substitute_all(bound.type_arg_types, binding);

            if (bound.to.sym() != nullptr && !satisfies(table, types, arg, *bound.to.sym(), required, used)) {
                return false;
            }
        }
    }

    return true;
}

bool impl_applies(const ImplTable &table, TypeTable &types, const ImplInfo &impl, const SemType *type,
                  std::unordered_set<const ImplInfo *> *used) {
    ImplTable::Answer answer = remembered(table, {type, nullptr, &impl}, [&] {
        ImplTable::Answer computed;
        std::unordered_set<const ImplInfo *> rests_on;
        computed.yes = bounds_hold(table, types, impl, type, &rests_on);
        computed.rests_on.assign(rests_on.begin(), rests_on.end());

        return computed;
    });

    if (used != nullptr) {
        used->insert(answer.rests_on.begin(), answer.rests_on.end());
    }

    return answer.yes;
}

const TraitFunctions *find_operator_functions(const TypeFunctions &functions, std::string_view trait) {
    auto is_operator = [trait](const TraitFunctions &entry) {
        const OperatorTrait *row = find_operator_trait(*entry.impl->trait);

        return row != nullptr && row->trait == trait;
    };
    auto found = std::ranges::find_if(functions.traits, is_operator);

    return found != functions.traits.end() ? &*found : nullptr;
}

const TraitFunctions *find_std_functions(const TypeFunctions &functions, std::string_view home, std::string_view name) {
    auto is_trait = [&](const TraitFunctions &entry) { return is_std(entry.impl->trait, home, name); };
    auto found = std::ranges::find_if(functions.traits, is_trait);

    return found != functions.traits.end() ? &*found : nullptr;
}

const Decl *find_trait_function(const TraitDecl &trait, const std::string &name) {
    for (const DeclGroup *item : trait.items) {
        if (const Decl *decl = item->decl; decl != nullptr) {
            if (decl->name.name == name) {
                return decl;
            }
        }
    }

    return nullptr;
}

std::string out_of_scope_hint(const std::string &name, const std::vector<std::string> &impl_modules) {
    return "; '" + name + "' is defined in " +
           (impl_modules.size() == 1 ? "an impl in module '" : "impls in modules '") + join_path(impl_modules, "', '") +
           "', which this file does not import (spec 3.5)";
}

std::string impl_function_spelling(const Symbol &function) {
    const ImplInfo &impl = *function.impl;
    std::string trait = impl.trait != nullptr ? impl.trait->name + "::" : "";

    return impl.type->name + "::" + trait + function.name;
}

std::string impl_type_spelling(const Symbol &type) {
    return type.is_c_struct() ? type.name : "struct " + type.name;
}

} // namespace cove
