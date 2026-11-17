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

    const Symbol *cove = qualified ? binding->second->scope.find_own(name) : find_unqualified(module.scope, name);
    const CDeclarations &c = qualified ? binding->second->c_exported : module.c_visible;
    auto found = c.typedefs.find(name);
    const SemType *type = cove == nullptr && found != c.typedefs.end() ? found->second.type : nullptr;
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
