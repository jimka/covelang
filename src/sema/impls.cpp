#include "sema/impls.h"

#include <algorithm>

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

    SemType unqualified = *type;
    unqualified.quals = 0;
    auto found = table.type_symbols.find(mangled_type(&unqualified));

    return found == table.type_symbols.end() ? nullptr : &found->second;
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
    auto found = table.by_type.find(&type);

    if (found == table.by_type.end()) {
        return result;
    }

    for (const ImplInfo *impl : found->second.trait_impls) {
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
    return inherent_function(table, &type, function.name);
}

const ImplInfo *find_trait_impl(const ImplTable &table, const Symbol &type, const Symbol &trait) {
    auto found = table.by_type.find(&type);

    if (found == table.by_type.end()) {
        return nullptr;
    }

    for (const ImplInfo *impl : found->second.trait_impls) {
        if (impl->trait == &trait) {
            return impl;
        }
    }

    return nullptr;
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
