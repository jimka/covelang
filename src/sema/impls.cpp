// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "sema/impls.h"

#include <algorithm>
#include <array>

#include "program.h"
#include "sema/types.h"

namespace cove {

namespace {

/** The function named `name` of `owner`'s inherent impls, or null; `owner` may be null. */
Symbol *inherent_function(const ImplTable &table, const Symbol *owner, const std::string &name) {
    auto impls = table.by_type.find(owner);

    if (impls == table.by_type.end()) {
        return nullptr;
    }

    auto it = impls->second.inherent_functions.find(name);

    return it == impls->second.inherent_functions.end() ? nullptr : it->second;
}

/** The operator traits' operators (spec 8.8); each trait's first row gives its operator in messages. */
constexpr std::array OPERATORS{
    OperatorTrait{"==", "Eq", "equals", "", "", true},      OperatorTrait{"!=", "Eq", "equals", "!", "", true},
    OperatorTrait{"<", "Ord", "compare", "(", " < 0)", true}, OperatorTrait{"<=", "Ord", "compare", "(", " <= 0)", true},
    OperatorTrait{">", "Ord", "compare", "(", " > 0)", true}, OperatorTrait{">=", "Ord", "compare", "(", " >= 0)", true},
    OperatorTrait{"+", "Add", "add", "", "", false},         OperatorTrait{"-", "Sub", "sub", "", "", false},
    OperatorTrait{"*", "Mul", "mul", "", "", false},         OperatorTrait{"/", "Div", "div", "", "", false},
};

/** The trait impls of `owner`, which may be null; empty if it has none. */
const std::vector<ImplInfo *> &trait_impls_of(const ImplTable &table, const Symbol *owner) {
    static const std::vector<ImplInfo *> none;
    auto found = table.by_type.find(owner);

    return found != table.by_type.end() ? found->second.trait_impls : none;
}

/** The first trait impl of `type`'s own symbol, then of its shared_impl_symbol, whose trait `matches`. */
template <typename Match>
const ImplInfo *own_or_generic_impl(const ImplTable &table, const SemType *type, Match matches) {
    for (const Symbol *owner : {impl_type_symbol(table, type), shared_impl_symbol(table, type)}) {
        for (const ImplInfo *impl : trait_impls_of(table, owner)) {
            if (matches(*impl->trait)) {
                return impl;
            }
        }
    }

    return nullptr;
}

} // namespace

/** Spec 3.5: the impl's module is the current module, one it imports directly, or one such a module re-exports. */
bool impl_in_scope(const Module &from, const Module &impl_module) {
    auto imports_it = [&impl_module](const Import &import) {
        return import.target != nullptr &&
               (import.target == &impl_module || std::ranges::find(import.target->reexports, &impl_module) !=
                                                     import.target->reexports.end());
    };

    return &from == &impl_module || std::any_of(from.imports.imports.begin(), from.imports.imports.end(), imports_it);
}

Symbol *ImplLookup::any() const {
    if (outcome == Outcome::Found) {
        return function;
    }

    return outcome == Outcome::Ambiguous ? candidates.front() : nullptr;
}

const Symbol *impl_type_symbol(const ImplTable &table, const SemType *type) {
    if (type->kind == SemKind::Tag && type->tag->type_args.empty()) {
        return type->tag->sym;
    }

    // Impls are for structs, built-in, vector and matrix types and pointers to them (spec 3.8); mangled_type would
    // spell an array, the type of nullptr or an unknown type as `int`.
    const SemType *inner = type;

    while (inner->kind == SemKind::Pointer) {
        inner = inner->base;
    }

    if (inner->kind != SemKind::Tag && inner->kind != SemKind::Builtin && inner->kind != SemKind::Vector &&
        inner->kind != SemKind::Matrix) {
        return nullptr;
    }

    SemType unqualified = *type;
    unqualified.quals = 0;
    auto found = table.type_symbols.find(mangled_type(&unqualified));

    return found == table.type_symbols.end() ? nullptr : &found->second;
}

const Symbol *shared_impl_symbol(const ImplTable &table, const SemType *type) {
    const TagInfo *tag = type->kind == SemKind::Tag ? type->tag : nullptr;
    bool c_definition = tag != nullptr && tag->def == nullptr && !tag->c_declared_only && tag->type_args.empty();
    auto declared = c_definition ? table.declared_c_structs.find(tag->name) : table.declared_c_structs.end();

    return tag != nullptr && !tag->type_args.empty() ? tag->sym
           : declared != table.declared_c_structs.end() ? declared->second
                                                        : nullptr;
}

/**
 * Spec 3.4 steps 3–4: an inherent function of the wanted kind in scope wins, the type's own before its generic's (spec
 * 8.6); otherwise exactly one trait impl in scope may define one. A function that exists but is out of scope is
 * reported back for the caller's hint, and still hides its generic's.
 */
ImplLookup lookup_impl_function(const ImplTable &table, const Symbol &type, const std::string &name, const Module &from,
                                ImplFunctionKind kind, const Symbol *generic) {
    ImplLookup result;

    auto is_wanted = [kind](const Symbol *function) {
        return function != nullptr && function->decl->has_self == (kind == ImplFunctionKind::Method);
    };

    Symbol *function = inherent_function(table, &type, name);
    function = is_wanted(function) ? function : inherent_function(table, generic, name);
    function = is_wanted(function) ? function : nullptr;

    if (function != nullptr && impl_in_scope(from, *function->impl->module)) {
        result.outcome = ImplLookup::Outcome::Found;
        result.function = function;

        return result;
    }

    result.out_of_scope = function;

    std::vector<const ImplInfo *> impls(trait_impls_of(table, &type).begin(), trait_impls_of(table, &type).end());

    // The generic's impl of a trait counts only where the instance has none of its own (spec 8.6).
    for (const ImplInfo *impl : trait_impls_of(table, generic)) {
        if (find_trait_impl(table, type, *impl->trait) == nullptr) {
            impls.push_back(impl);
        }
    }

    for (const ImplInfo *impl : impls) {
        auto it = impl->functions.find(name);

        if (it == impl->functions.end() || !is_wanted(it->second)) {
            continue;
        }

        if (impl_in_scope(from, *impl->module)) {
            result.candidates.push_back(it->second);
        } else if (result.out_of_scope == nullptr) {
            result.out_of_scope = it->second;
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

const Symbol *hiding_function(const ImplTable &table, const Symbol &type, const Symbol &function) {
    if (function.impl->trait == nullptr) {
        return inherent_function(table, &type, function.name);
    }

    const ImplInfo *impl = find_trait_impl(table, type, *function.impl->trait);

    return impl != nullptr && impl->functions.contains(function.name) ? impl->functions.at(function.name) : nullptr;
}

CopiedFunction copied_function(const ImplTable &table, TypeTable &types, const Symbol &generic,
                               std::vector<const SemType *> args) {
    const std::vector<TypeParam> *head = generic.impl_type_params();
    auto own = args.begin() + static_cast<std::ptrdiff_t>(head != nullptr ? head->size() : 0);
    const Symbol *type = head != nullptr ? impl_type_symbol(table, types.tag_type(types.instance_tag(
                                               *generic.impl->type, {args.begin(), own})))
                                         : nullptr;
    const Symbol *hider = type != nullptr ? hiding_function(table, *type, generic) : nullptr;

    return hider != nullptr ? CopiedFunction{hider, {own, args.end()}} : CopiedFunction{&generic, std::move(args)};
}

const ImplInfo *find_trait_impl(const ImplTable &table, const Symbol &type, const Symbol &trait) {
    for (const ImplInfo *impl : trait_impls_of(table, &type)) {
        if (impl->trait == &trait) {
            return impl;
        }
    }

    return nullptr;
}

const ImplInfo *find_type_trait_impl(const ImplTable &table, const SemType *type, const Symbol &trait) {
    return own_or_generic_impl(table, type, [&trait](const Symbol &candidate) { return &candidate == &trait; });
}

const OperatorTrait *find_operator(std::string_view op) {
    auto row = std::ranges::find(OPERATORS, op, &OperatorTrait::op);

    return row != OPERATORS.end() ? &*row : nullptr;
}

const OperatorTrait *find_operator_trait(const Symbol &trait) {
    auto row = std::ranges::find(OPERATORS, std::string_view(trait.name), &OperatorTrait::trait);
    bool in_ops = trait.kind == SymbolKind::Trait && trait.module != nullptr && trait.module->name == "std::ops";

    return in_ops && row != OPERATORS.end() ? &*row : nullptr;
}

bool callable_on_bound(const Symbol &trait) {
    const OperatorTrait *row = find_operator_trait(trait);

    return row == nullptr || row->trait == "Ord";
}

/**
 * Spec 8.8: `Eq` arithmetic types and pointers, `Ord` also but no function pointers or complex types, the others
 * arithmetic builtins and vectors. Vectors meet neither `Eq` nor `Ord`, since their `==` gives one `bool` and `<` a
 * lane mask (spec 7.11).
 */
bool satisfies_intrinsically(const SemType *type, std::string_view trait) {
    bool pointer = type->kind == SemKind::Pointer;
    bool arithmetic = (type->kind == SemKind::Builtin && is_arithmetic(type)) || type->kind == SemKind::Vector;

    // C has no `<` on function pointers or complex numbers.
    if (trait == "Ord") {
        return (is_arithmetic(type) && !is_complex(type)) || (pointer && type->base->kind != SemKind::Function);
    }

    return trait == "Eq" ? is_arithmetic(type) || pointer : arithmetic;
}

const ImplInfo *find_operator_impl(const ImplTable &table, const SemType *type, std::string_view trait) {
    return own_or_generic_impl(table, type, [trait](const Symbol &candidate) {
        const OperatorTrait *row = find_operator_trait(candidate);

        return row != nullptr && row->trait == trait;
    });
}

const Decl *find_trait_function(const TraitDecl &trait, const std::string &name) {
    for (const DeclGroup *item : trait.items) {
        for (const Decl *decl : item->decls) {
            if (decl->name.name == name) {
                return decl;
            }
        }
    }

    return nullptr;
}

std::string out_of_scope_hint(const std::string &name, const Module &impl_module) {
    return "; '" + name + "' is defined in an impl in module '" + impl_module.name +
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
