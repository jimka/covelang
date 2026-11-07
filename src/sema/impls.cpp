#include "sema/impls.h"

#include <algorithm>

#include "program.h"

namespace cove {

ImplInfo &ImplTable::add(ImplDecl &decl, Module &module, Symbol &type, Symbol *trait) {
    ImplInfo &info = _impls.emplace_back();
    info.decl = &decl;
    info.module = &module;
    info.type = &type;
    info.trait = trait;

    return info;
}

TypeImpls &ImplTable::impls_of(const Symbol &type) {
    return _by_type[&type];
}

const TypeImpls *ImplTable::find(const Symbol &type) const {
    auto it = _by_type.find(&type);

    return it == _by_type.end() ? nullptr : &it->second;
}

const std::deque<ImplInfo> &ImplTable::all() const {
    return _impls;
}

/** Spec 3.5: the impl's module is the current module or one it imports directly. */
bool impl_in_scope(const Module &from, const Module &impl_module) {
    return &from == &impl_module || std::find(from.deps.begin(), from.deps.end(), &impl_module) != from.deps.end();
}

Symbol *ImplLookup::any() const {
    if (outcome == Outcome::Found) {
        return function;
    }

    return outcome == Outcome::Ambiguous ? candidates.front() : nullptr;
}

/**
 * Spec 3.4 steps 3–4: an inherent function of the wanted kind in scope wins; otherwise exactly one trait impl in scope
 * may define one. A function that exists but is out of scope is reported back for the caller's hint.
 */
ImplLookup lookup_impl_function(const ImplTable &table, const Symbol &type, const std::string &name, const Module &from,
                                ImplFunctionKind kind) {
    ImplLookup result;
    const TypeImpls *impls = table.find(type);

    if (impls == nullptr) {
        return result;
    }

    auto is_wanted = [kind](const Symbol *function) {
        return function->decl->has_self == (kind == ImplFunctionKind::Method);
    };

    if (auto it = impls->inherent_functions.find(name); it != impls->inherent_functions.end() && is_wanted(it->second)) {
        if (impl_in_scope(from, *it->second->impl->module)) {
            result.outcome = ImplLookup::Outcome::Found;
            result.function = it->second;

            return result;
        }

        result.out_of_scope = it->second;
    }

    for (const ImplInfo *impl : impls->trait_impls) {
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

const ImplInfo *find_trait_impl(const ImplTable &table, const Symbol &type, const Symbol &trait) {
    const TypeImpls *impls = table.find(type);

    if (impls == nullptr) {
        return nullptr;
    }

    for (const ImplInfo *impl : impls->trait_impls) {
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

} // namespace cove
