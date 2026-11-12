#include "sema/lookup.h"

#include <unordered_set>

#include "support/diag.h"

namespace cove {

namespace {

/**
 * One step of struct_behind: the struct a typedef's plain base type names, the next typedef of a chain, or null if
 * the typedef's type is anything else.
 */
Symbol *typedef_target(const Symbol &typedef_sym) {
    const Decl *decl = typedef_sym.decl;

    if (decl == nullptr || decl->group == nullptr) {
        return nullptr;
    }

    const Type *base = decl->group->base;
    bool plain = decl->type == base && base->quals == 0 && base->attrs.empty();

    if (!plain) {
        return nullptr;
    }

    bool struct_reference = base->kind == TypeKind::Tag && base->tag->kind == TagKind::Struct && base->tag->has_name();

    if (!struct_reference && base->kind != TypeKind::Named) {
        return nullptr;
    }

    const Module &module = *typedef_sym.module;
    const std::vector<Ident> &segments = struct_reference ? base->tag->name.segments : base->name.segments;

    if (reference_length(module, segments) != segments.size()) {
        return nullptr;
    }

    Symbol *target = lookup_module_level(module, segments);

    // `struct X` must name a tag; a type name may name a tag or another typedef.
    if (target == nullptr || (struct_reference && target->kind != SymbolKind::Tag)) {
        return nullptr;
    }

    return target;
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

    const Module &target = *binding->second;
    const Ident &member = reference[1];
    Symbol *sym = target.scope.find_own(member.name);

    if (sym == nullptr) {
        error(member.loc, "module '" + target.name + "' has no declaration named '" + member.name + "'");

        return nullptr;
    }

    if (sym->is_static) {
        error(member.loc, "'" + member.name + "' is static in module '" + target.name + "'");

        return nullptr;
    }

    return sym;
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
    // A malformed program can make a typedef cycle (`typedef A B; typedef B A;`), so the walk remembers each step.
    std::unordered_set<const Symbol *> visited;
    Symbol *current = &sym;

    while (current != nullptr && visited.insert(current).second) {
        if (current->kind == SymbolKind::Tag) {
            return current->tag_kind == TagKind::Struct ? current : nullptr;
        }

        if (current->kind != SymbolKind::Typedef) {
            return nullptr;
        }

        current = typedef_target(*current);
    }

    return nullptr;
}

} // namespace cove
