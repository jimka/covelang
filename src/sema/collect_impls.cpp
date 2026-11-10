#include <memory>

#include "sema/collect_internal.h"
#include "sema/lookup.h"
#include "support/diag.h"

// Declaration collection for impl blocks (spec 3): resolves each impl's struct and trait, gives every impl function a
// symbol and its mangled name (spec 3.6), and checks the program-wide rules that need no types: unique inherent
// names (spec 3.2), one impl per type per trait (spec 3.3) and the orphan rule (spec 3.5). Trait conformance needs
// types and is checked by the type checker.

namespace cove {

namespace {

/** Resolve an impl's struct (spec 3): a struct declared in a Cove module. Reports and returns null otherwise. */
Symbol *resolve_impl_struct(const Module &module, const NamePath &path) {
    if (reference_length(module, path.segments) != path.segments.size()) {
        error(path.loc(), "'" + path.spelling() + "' does not name a struct (spec 3)");

        return nullptr;
    }

    Symbol *sym = lookup_module_level(module, path.segments);

    if (sym == nullptr) {
        if (!path.is_qualified()) {
            error(path.loc(), "unknown struct '" + path.spelling() + "' in impl; impl blocks need a struct declared in a "
                              "Cove module (spec 3)");
        }

        return nullptr;
    }

    Symbol *target = struct_behind(*sym);

    if (target == nullptr) {
        error(path.loc(), "'" + path.spelling() + "' is not a struct; impl blocks attach functions to structs (spec 3)");

        return nullptr;
    }

    return target;
}

/** Resolve the trait of `impl Tr for T` (spec 3.3). Reports and returns null if it is not a trait. */
Symbol *resolve_impl_trait(const Module &module, const NamePath &path) {
    if (reference_length(module, path.segments) != path.segments.size()) {
        error(path.loc(), "'" + path.spelling() + "' does not name a trait (spec 3)");

        return nullptr;
    }

    Symbol *sym = lookup_module_level(module, path.segments);

    if (sym == nullptr) {
        if (!path.is_qualified()) {
            error(path.loc(), "unknown trait '" + path.spelling() + "'");
        }

        return nullptr;
    }

    if (sym->kind != SymbolKind::Trait) {
        error(path.loc(), "'" + path.spelling() + "' is not a trait");

        return nullptr;
    }

    return sym;
}

/** Spec 3.5: a trait impl lives in the module that declares the type or the one that declares the trait. */
bool check_orphan_rule(const Module &module, const ImplDecl &impl, const Symbol &type, const Symbol &trait) {
    if (&module == type.module || &module == trait.module) {
        return true;
    }

    error(impl.loc, "impl of trait '" + trait.name + "' for '" + type.name + "' must be in module '" + type.module->name +
                        "', which declares '" + type.name + "', or in module '" + trait.module->name +
                        "', which declares '" + trait.name + "' (orphan rule, spec 3.5)");

    return false;
}

/** Spec 3.3: report a second impl of the same trait for the same type. */
bool implements_already(const ImplTable &table, const ImplDecl &impl, const Symbol &type, const Symbol &trait) {
    const ImplInfo *previous = find_trait_impl(table, type, trait);

    if (previous == nullptr) {
        return false;
    }

    error(impl.loc, "'" + type.name + "' already implements trait '" + trait.name + "' (spec 3.3)");
    note(previous->decl->loc, "previous impl is here");

    return true;
}

/** The path of a module-level declaration as spec 3.6 uses it: module prefix plus source name, ignoring [[export]]. */
std::string symbol_path(const Symbol &sym) {
    return sym.module->mangle_prefix + "__" + sym.name;
}

/** Spec 3.6: `<path of T>__m` or `<path of T>__<path of Tr>__m`, unless `[[export]]` names the function. */
std::string impl_function_c_name(const ImplInfo &info, const Decl &decl) {
    if (std::string exported = export_name(decl.group->attrs, decl.attrs); !exported.empty()) {
        return exported;
    }

    std::string name = symbol_path(*info.type) + "__";

    if (info.trait != nullptr) {
        name += symbol_path(*info.trait) + "__";
    }

    return name + decl.name.name;
}

/** The function already defined under `decl`'s name where it would clash (spec 3.2, 3.3), or null. */
const Symbol *clashing_function(const ImplInfo &info, const TypeImpls &impls, const Decl &decl) {
    const std::unordered_map<std::string, Symbol *> &names = info.trait == nullptr ? impls.inherent_functions
                                                                                    : info.functions;
    auto it = names.find(decl.name.name);

    return it == names.end() ? nullptr : it->second;
}

/** Give one impl function its symbol and C name, unless its name clashes (spec 3.2, 3.3). */
void add_impl_function(Module &module, ImplInfo &info, TypeImpls &impls, Decl &decl) {
    const std::string &name = decl.name.name;

    if (const Symbol *previous = clashing_function(info, impls, decl)) {
        std::string message = info.trait == nullptr
                                  ? "'" + info.type->name + "' already has a function named '" + name + "' (spec 3.2)"
                                  : "redefinition of '" + name + "'";
        error(decl.name.loc, message);
        note(previous->loc, "previous definition is here");

        return;
    }

    auto sym = std::make_unique<Symbol>();
    sym->kind = SymbolKind::Function;
    sym->name = name;
    sym->module = &module;
    sym->loc = decl.name.loc;
    sym->decl = &decl;
    sym->definition = &decl;
    sym->impl = &info;
    sym->c_name = impl_function_c_name(info, decl);

    Symbol *raw = sym.get();
    module.scope.impl_functions.push_back(std::move(sym));
    info.functions[name] = raw;

    if (info.trait == nullptr) {
        impls.inherent_functions[name] = raw;
    }

    decl.sym = raw;
    decl.c_name = raw->c_name;
}

/** Register one impl block (spec 3.2, 3.3, 3.5). */
void collect_impl(ImplTable &table, Module &module, ImplDecl &impl) {
    Symbol *type = resolve_impl_struct(module, impl.target);
    Symbol *trait = impl.is_trait_impl() ? resolve_impl_trait(module, impl.trait) : nullptr;

    if (type == nullptr || (impl.is_trait_impl() && trait == nullptr)) {
        return;
    }

    impl.target.sym = type;
    impl.trait.sym = trait;

    if (trait != nullptr && (!check_orphan_rule(module, impl, *type, *trait) || implements_already(table, impl, *type, *trait))) {
        return;
    }

    TypeImpls &impls = table.impls_of(*type);
    ImplInfo &info = table.add(impl, module, *type, trait);

    for (DeclGroup *item : impl.items) {
        if (item->kind == GroupKind::Declarations) {
            add_impl_function(module, info, impls, *item->decls.front());
        }
    }

    if (trait != nullptr) {
        impls.trait_impls.push_back(&info);
    }
}

} // namespace

void collect_impls(Program &program) {
    for (const auto &module : program.modules) {
        for (DeclGroup *group : module->ast.items) {
            if (group->kind == GroupKind::Impl) {
                collect_impl(program.impls, *module, *group->impl);
            }
        }
    }
}

} // namespace cove
