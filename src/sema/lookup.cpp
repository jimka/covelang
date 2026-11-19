#include "sema/lookup.h"

#include <unordered_set>

#include "support/diag.h"

namespace cove {

namespace {

/**
 * The base type of a typedef if it is plain (no declarator parts, qualifiers or attributes) and a struct reference or
 * a type name; else null.
 */
const Type *plain_base(const Symbol &typedef_sym) {
    const Decl *decl = typedef_sym.decl;

    if (decl == nullptr || decl->group == nullptr) {
        return nullptr;
    }

    const Type *base = decl->group->base;
    bool plain = decl->type == base && base->quals == 0 && base->attrs.empty();
    bool struct_reference = base->kind == TypeKind::Tag && base->tag->kind == TagKind::Struct && base->tag->has_name();

    return plain && (struct_reference || base->kind == TypeKind::Named) ? base : nullptr;
}

/**
 * One step of chain_end: the struct a typedef's plain base type names, the next typedef of a chain, or null if
 * the typedef's type is anything else.
 */
Symbol *typedef_target(const Symbol &typedef_sym) {
    const Type *base = plain_base(typedef_sym);

    if (base == nullptr) {
        return nullptr;
    }

    bool struct_reference = base->kind == TypeKind::Tag;
    const Module &module = *typedef_sym.module;
    const std::vector<Ident> &segments = struct_reference ? base->tag->name.segments : base->name.segments;

    // A C typedef that `m::name` reaches is no Cove declaration to report missing; c_struct_behind follows it.
    if (reference_length(module, segments) != segments.size() ||
        (!struct_reference && c_typedef_struct(module, segments) != nullptr)) {
        return nullptr;
    }

    Symbol *target = lookup_module_level(module, segments);

    // `struct X` must name a tag; a type name may name a tag or another typedef.
    if (target == nullptr || (struct_reference && target->kind != SymbolKind::Tag)) {
        return nullptr;
    }

    return target;
}

/** Where a typedef chain ends: a non-typedef, or a typedef naming nothing in Cove or closing a cycle. */
Symbol *chain_end(Symbol &sym) {
    std::unordered_set<const Symbol *> visited;
    Symbol *current = &sym;

    while (current->kind == SymbolKind::Typedef && visited.insert(current).second) {
        Symbol *next = typedef_target(*current);

        if (next == nullptr) {
            return current;
        }

        current = next;
    }

    return current;
}

} // namespace

size_t reference_length(const Module &module, std::span<const Ident> segments) {
    bool module_qualified = segments.size() >= 2 && module.scope.module_bindings.count(segments[0].name) > 0;

    return module_qualified ? 2 : 1;
}

Symbol *find_unqualified(const ModuleScope &scope, const std::string &name) {
    if (Symbol *own = scope.find_own(name)) {
        return own;
    }

    auto imported = scope.imported.find(name);

    return imported == scope.imported.end() ? nullptr : imported->second;
}

std::vector<Symbol *> exported_declarations(const Module &target, const std::string &name) {
    if (Symbol *own = target.scope.find_own(name)) {
        return {own};
    }

    // Depth by depth, as member lookup searches composed structs (spec 5.2); a module reached twice counts once.
    std::vector<Symbol *> found;
    std::vector<const Module *> level{&target};
    std::unordered_set<const Module *> seen{&target};

    while (found.empty() && !level.empty()) {
        std::vector<const Module *> next;

        for (const Module *module : level) {
            for (const Import &import : module->imports.imports) {
                const Module *reexported = import.passes_on(name) ? import.target : nullptr;

                if (reexported == nullptr || !seen.insert(reexported).second) {
                    continue;
                }

                Symbol *sym = reexported->scope.find_own(name);

                if (sym == nullptr) {
                    next.push_back(reexported); // search its own re-exports one depth further
                } else if (!sym->is_static) {
                    found.push_back(sym);
                }
            }
        }

        level = std::move(next);
    }

    return found;
}

Symbol *lookup_exported(const Module &target, const std::string &name, const Loc &loc) {
    std::vector<Symbol *> found = exported_declarations(target, name);

    if (found.empty()) {
        error(loc, "module '" + target.name + "' has no declaration named '" + name + "'");

        return nullptr;
    }

    if (found.size() > 1) {
        error(loc, "'" + name + "' is ambiguous in module '" + target.name + "': modules '" + found[0]->module->name +
                       "' and '" + found[1]->module->name + "', which it re-exports, both declare it (spec 2.5)");

        return nullptr;
    }

    if (found[0]->is_static) {
        error(loc, "'" + name + "' is static in module '" + target.name + "'");

        return nullptr;
    }

    return found[0];
}

Symbol *lookup_module_level(const Module &module, std::span<const Ident> reference) {
    const ModuleScope &scope = module.scope;
    const std::string &first = reference[0].name;

    if (reference.size() == 1) {
        return find_unqualified(scope, first);
    }

    auto binding = scope.module_bindings.find(first);

    if (binding == scope.module_bindings.end()) {
        return nullptr;
    }

    return lookup_exported(*binding->second, reference[1].name, reference[1].loc);
}

Symbol *lookup_trait(const Module &module, std::span<const Ident> reference, const Loc &loc) {
    Symbol *sym = lookup_module_level(module, reference);
    std::string spelling = reference.size() == 1 ? reference[0].name : reference[0].name + "::" + reference[1].name;

    if (sym == nullptr) {
        if (reference.size() == 1) {
            error(loc, "unknown trait '" + spelling + "'");
        }

        return nullptr;
    }

    if (sym->kind != SymbolKind::Trait) {
        error(loc, "'" + spelling + "' is not a trait");

        return nullptr;
    }

    return sym;
}

Symbol *struct_behind(Symbol &sym) {
    Symbol *end = chain_end(sym);

    return end->kind == SymbolKind::Tag && end->tag_kind == TagKind::Struct ? end : nullptr;
}

TagInfo *c_typedef_struct(const Module &module, std::span<const Ident> reference) {
    const std::string &name = reference.back().name;
    auto binding = module.scope.module_bindings.find(reference[0].name);
    bool qualified = reference.size() > 1;

    if (reference.size() > 2 || (qualified && binding == module.scope.module_bindings.end())) {
        return nullptr;
    }

    bool has_cove = qualified ? !exported_declarations(*binding->second, name).empty()
                              : find_unqualified(module.scope, name) != nullptr;

    const CDeclarations &c = qualified ? binding->second->c_exported : module.c_visible;
    auto found = c.typedefs.find(name);
    const SemType *type = !has_cove && found != c.typedefs.end() ? found->second.type : nullptr;
    bool is_struct = type != nullptr && type->kind == SemKind::Tag && type->tag->kind == TagKind::Struct;

    return is_struct && type->quals == 0 ? type->tag : nullptr;
}

TagInfo *c_struct_behind(Symbol &sym, const TypeTable &types) {
    Symbol *end = chain_end(sym);
    const Type *base = end->kind == SymbolKind::Typedef ? plain_base(*end) : nullptr;

    if (base == nullptr || base->kind == TypeKind::Named) {
        return base == nullptr ? nullptr : c_typedef_struct(*end->module, base->name.segments);
    }

    const std::string &tag = base->tag->name.segments[0].name;
    bool names_c = !base->tag->name.is_qualified() && find_unqualified(end->module->scope, tag) == nullptr;

    return names_c ? types.find_c_tag(TagKind::Struct, tag) : nullptr;
}

} // namespace cove
