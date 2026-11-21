#include <memory>

#include "sema/collect_internal.h"
#include "sema/lookup.h"
#include "support/diag.h"

// Declaration collection for impl blocks (spec 3): resolves each impl's struct, which may be a C struct (spec 3.7), and
// trait, gives every impl function a symbol and its mangled name (spec 3.6), and checks the program-wide rules that
// need no types: unique inherent names (spec 3.2), one impl per type per trait (spec 3.3) and the orphan rule (spec
// 3.5). Trait conformance needs types and is checked by the type checker.

namespace cove {

namespace {

/**
 * The symbol of C struct `tag` (spec 3.7), made by the first impl that names it: named as messages name the tag
 * (`struct tm`, `div_t`), however impls spell it, and `c_name` that impl's spelling in the generated C (`main__Pair`).
 */
Symbol &c_struct_symbol(Program &program, TagInfo &tag, const std::string &c_name, const Loc &loc) {
    auto [entry, is_new] = program.impls.c_structs.try_emplace(&tag);
    Symbol &sym = entry->second;

    if (is_new) {
        sym.kind = SymbolKind::Tag;
        sym.name = tag.name;
        sym.c_name = c_name;
        sym.loc = loc;
        program.types.attach_symbol(tag, sym);
    }

    return sym;
}

/**
 * Resolve an impl's struct (spec 3): a struct declared in a Cove module, or a C struct named by a C typedef, a Cove
 * typedef of one or `struct X` (spec 3.7). Reports and returns null otherwise.
 */
Symbol *resolve_impl_struct(Program &program, const Module &module, const ImplDecl &impl) {
    const NamePath &path = impl.target;

    if (reference_length(module, path.segments) != path.segments.size()) {
        error(path.loc(), "'" + path.spelling() + "' does not name a struct (spec 3)");

        return nullptr;
    }

    bool is_tag = impl.target_is_tag;
    std::string spelling = (is_tag ? "struct " : "") + path.segments.back().name;
    TagInfo *c_struct = is_tag ? nullptr : c_typedef_struct(module, path.segments);
    Symbol *sym = c_struct != nullptr ? nullptr : lookup_module_level(module, path.segments);
    Symbol *target = sym != nullptr && (!is_tag || sym->kind == SymbolKind::Tag) ? struct_behind(*sym) : nullptr;

    if (is_tag && sym == nullptr && !path.is_qualified()) {
        c_struct = program.types.find_c_tag(TagKind::Struct, path.segments[0].name);
    } else if (!is_tag && sym != nullptr && target == nullptr) {
        c_struct = c_struct_behind(*sym, program.types);
    }

    // A Cove typedef of a C struct is printed as the typedef's C name.
    if (c_struct != nullptr) {
        return &c_struct_symbol(program, *c_struct, sym != nullptr ? sym->c_name : spelling, path.loc());
    }

    bool c_typedef = !is_tag && !path.is_qualified() && module.c_visible.typedefs.contains(spelling);

    if (target == nullptr && (sym != nullptr || c_typedef)) {
        error(path.loc(), "'" + path.spelling() + "' is not a struct; impl blocks attach functions to structs (spec 3)");
    } else if (target == nullptr && !path.is_qualified()) {
        error(path.loc(), "unknown struct '" + spelling + "' in impl; impl blocks need a struct declared in a Cove "
                          "module or a C header (spec 3)");
    }

    return target;
}

/** Resolve the trait of `impl Tr for T` (spec 3.3). Reports and returns null if it is not a trait. */
Symbol *resolve_impl_trait(const Module &module, const NamePath &path) {
    if (reference_length(module, path.segments) != path.segments.size()) {
        error(path.loc(), "'" + path.spelling() + "' does not name a trait (spec 3)");

        return nullptr;
    }

    return lookup_trait(module, path.segments, path.loc());
}

/**
 * Spec 3.5: a trait impl lives in the module that declares the type or the one that declares the trait; for a C
 * struct, which belongs to no module, only the latter (spec 3.7).
 */
bool check_orphan_rule(const Module &module, const ImplDecl &impl, const Symbol &type, const Symbol &trait) {
    if (&module == type.module || &module == trait.module) {
        return true;
    }

    bool is_c = type.is_c_struct();
    std::string owner = is_c ? "" : "module '" + type.module->name + "', which declares '" + type.name + "', or in ";
    std::string reason = is_c ? "; a C struct belongs to no module" : "";

    error(impl.loc, "impl of trait '" + trait.name + "' for '" + type.name + "' must be in " + owner + "module '" +
                        trait.module->name + "', which declares '" + trait.name + "'" + reason +
                        " (orphan rule, spec 3.5)");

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

/**
 * Spec 3.6: `<path of T>__m` or `<path of T>__<path of Tr>__m`, unless `[[export]]` names the function; for a C struct
 * the impl's module and T as the impl writes it stand for the path of T (spec 3.7).
 */
std::string impl_function_c_name(const ImplInfo &info, const Decl &decl) {
    if (std::string exported = export_name(decl.group->attrs, decl.attrs); !exported.empty()) {
        return exported;
    }

    std::string name = (info.type->is_c_struct()
                            ? info.module->mangle_prefix + "__" + info.decl->target.segments.back().name
                            : symbol_path(*info.type)) +
                       "__";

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
}

/** Register one impl block (spec 3.2, 3.3, 3.5). */
void collect_impl(Program &program, Module &module, ImplDecl &impl) {
    ImplTable &table = program.impls;
    Symbol *type = resolve_impl_struct(program, module, impl);
    Symbol *trait = impl.is_trait_impl() ? resolve_impl_trait(module, impl.trait) : nullptr;

    if (type == nullptr || (impl.is_trait_impl() && trait == nullptr)) {
        return;
    }

    if (type->is_generic()) {
        error(impl.target.loc(), "impls on generic structs are not supported yet; write a generic function that takes "
                                 "a '" + type->name + "<T> *' (spec 8.2)");

        return;
    }

    impl.target.sym = type;
    impl.trait.sym = trait;

    if (trait != nullptr && (!check_orphan_rule(module, impl, *type, *trait) || implements_already(table, impl, *type, *trait))) {
        return;
    }

    TypeImpls &impls = table.by_type[type];
    ImplInfo &info = table.all.emplace_back();
    info.decl = &impl;
    info.module = &module;
    info.type = type;
    info.trait = trait;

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
                collect_impl(program, *module, *group->impl);
            }
        }
    }
}

} // namespace cove
