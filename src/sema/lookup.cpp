// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "sema/lookup.h"

#include <algorithm>
#include <unordered_set>

#include "sema/collect.h"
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

    // A C typedef that `m::name` reaches is no Cove declaration to report missing; c_struct_behind or, for a typedef
    // of a built-in or pointer type, impl_head_type follows it (spec 3.8).
    if (reference_length(module, segments) != segments.size() ||
        (!struct_reference && c_typedef_type(module, segments) != nullptr)) {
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

/**
 * The type `struct X` names in an impl head (spec 8.6): a Cove struct, by its name or, where the module's C file does
 * not define the tag, its C name (printed_c_tag), else the C struct the module's C file means, else one a header of
 * the program defines; or null.
 */
const SemType *struct_reference_type(const Module &module, const TagDecl &tag, TypeTable &types) {
    const NamePath &name = tag.name;

    // A Cove type resolution bound by its C name, a typedef's tag included (printed_c_tag).
    if (name.by_c_name) {
        return types.tag_type(*name.c_tag);
    }

    bool named_here = name.sym == nullptr && reference_length(module, name.segments) == name.segments.size();
    Symbol *sym = name.sym != nullptr ? name.sym : named_here ? lookup_module_level(module, name.segments) : nullptr;

    if (sym != nullptr) {
        bool plain_tag = sym->kind == SymbolKind::Tag && !sym->is_generic();

        return plain_tag ? types.tag_type(types.tag_for_symbol(*sym)) : nullptr;
    }

    if (name.is_qualified()) {
        return nullptr;
    }

    const std::string &spelled = name.segments[0].name;
    TagInfo *in_file = c_tag_in(module, tag.kind, spelled);
    TagInfo *cove = printed_c_tag(module, types, tag.kind, spelled).tag;
    TagInfo *c_tag = cove != nullptr ? cove : in_file != nullptr ? in_file : types.find_c_tag(tag.kind, spelled);

    return c_tag != nullptr ? types.tag_type(*c_tag) : nullptr;
}

const SemType *named_head_type(const Module &module, const NamePath &path, TypeTable &types,
                               std::vector<const Symbol *> &expanding);

/** impl_head_type of `type`; `expanding` holds the Cove typedefs being read, so one that contains itself stops. */
const SemType *head_type(const Module &module, const Type &type, TypeTable &types,
                         std::vector<const Symbol *> &expanding) {
    const SemType *base = nullptr;
    bool bit_int = type.builtin == BuiltinKind::BitInt || type.builtin == BuiltinKind::UnsignedBitInt;

    if (type.kind == TypeKind::Builtin && !bit_int) {
        base = types.builtin(type.builtin);
    } else if (type.kind == TypeKind::Pointer) {
        const SemType *pointee = head_type(module, *type.base, types, expanding);
        base = pointee != nullptr ? types.pointer_to(pointee) : nullptr;
    } else if (type.kind == TypeKind::Named) {
        base = named_head_type(module, type.name, types, expanding);
    } else if (type.kind == TypeKind::Tag && !type.tag->has_body && type.tag->name.local.tag == nullptr) {
        base = struct_reference_type(module, *type.tag, types);
    }

    base = base != nullptr ? types.with_quals(base, type.quals) : nullptr;
    std::string problem;

    // `impl float<4>`, `impl float<4,4>`; `impl float<5>` says why it is no vector (spec 7.11, 7.17).
    if (base != nullptr && !type.lanes.name.empty()) {
        base = type.columns.name.empty() ? vector_type(types, base, type.lanes.name, problem)
                                         : matrix_type(types, base, type.columns.name, type.lanes.name, problem);
    }

    if (!problem.empty()) {
        error((type.columns.name.empty() ? type.lanes : type.columns).loc, problem);
    }

    return base;
}

/**
 * The type the Cove typedef `sym` declares, transparent as in type arguments (spec 8.3): its declared type, read in its
 * own module, with its vector attribute applied (spec 7.11); null when it names no type a head takes, or contains
 * itself, which `expanding` tells.
 */
const SemType *typedef_type(const Symbol &sym, TypeTable &types, std::vector<const Symbol *> &expanding) {
    if (sym.decl == nullptr || std::ranges::find(expanding, &sym) != expanding.end()) {
        return nullptr;
    }

    expanding.push_back(&sym);
    const SemType *type = head_type(*sym.module, *sym.decl->type, types, expanding);
    expanding.pop_back();
    const Attribute *vector = vector_attribute(sym.decl->attrs);
    std::string problem;

    return type != nullptr && vector != nullptr ? vector_attribute_type(types, *vector, type, problem) : type;
}

/** impl_head_type of a named type, with `expanding` as head_type has it. */
const SemType *named_head_type(const Module &module, const NamePath &path, TypeTable &types,
                               std::vector<const Symbol *> &expanding) {
    if (path.local.type_param != nullptr || path.local.decl != nullptr || path.local.tag != nullptr) {
        return nullptr;
    }

    bool named_here = path.sym == nullptr && reference_length(module, path.segments) == path.segments.size();
    const SemType *c_type = named_here && path.type_args.empty() ? c_typedef_type(module, path.segments) : nullptr;
    bool look_up = named_here && c_type == nullptr;  // a lookup of `m::name` reports a name m lacks
    Symbol *sym = path.sym != nullptr ? path.sym : look_up ? lookup_module_level(module, path.segments) : nullptr;

    if (c_type != nullptr || sym == nullptr) {
        return c_type;
    }

    if (sym->kind == SymbolKind::Typedef) {
        return path.type_args.empty() ? typedef_type(*sym, types, expanding) : nullptr;
    }

    const std::vector<TypeParam> *params = sym->type_params();
    bool fits = params != nullptr ? path.type_args.size() == params->size() : path.type_args.empty();
    std::vector<const SemType *> args;

    for (const Type *arg : path.type_args) {
        args.push_back(head_type(module, *arg, types, expanding));
    }

    if (sym->kind != SymbolKind::Tag || !fits || std::ranges::find(args, nullptr) != args.end()) {
        return nullptr;
    }

    return types.tag_type(args.empty() ? types.tag_for_symbol(*sym) : types.instance_tag(*sym, std::move(args)));
}

/** The tag `sym` gives the C tag `kind name` (spec 2.4): its own, or the tag without a name it names; else null. */
TagInfo *own_c_tag(TypeTable &types, const Symbol &sym, TagKind kind, std::string_view name) {
    const TagDecl *named = sym.kind == SymbolKind::Typedef ? sym.decl->group->defined_tag() : nullptr;
    bool tag = sym.kind == SymbolKind::Tag && !sym.is_generic() && sym.tag_kind == kind;
    bool typedef_tag = named != nullptr && named->typedef_sym == &sym && named->kind == kind;

    return sym.c_name != name ? nullptr
           : tag              ? &types.tag_for_symbol(sym)
           : typedef_tag      ? &types.tag_for_definition(*named)
                              : nullptr;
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

    return imported == scope.imported.end() ? nullptr : imported->second.sym;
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

Symbol *exported_c_symbol(const Module &module, const Module &target, const std::string &name) {
    auto declares = [&](const Symbol &sym) {
        bool declared = sym.kind == SymbolKind::Function || sym.kind == SymbolKind::Variable;

        return declared && sym.c_name == name && !sym.is_generic() && (!sym.is_static || &target == &module);
    };
    std::vector<const Module *> reached{&target};
    reached.insert(reached.end(), target.reexports.begin(), target.reexports.end());

    for (const Module *each : reached) {
        for (const auto &[spelling, sym] : each->scope.symbols) {
            if (declares(*sym)) {
                return sym.get();
            }
        }

        for (const auto &sym : each->scope.impl_functions) {
            if (declares(*sym)) {
                return sym.get();
            }
        }
    }

    return nullptr;
}

PrintedTag printed_c_tag(const Module &module, TypeTable &types, TagKind kind, const std::string &name) {
    TagInfo *in_file = c_tag_in(module, kind, name);

    // A definition of the module's C file wins.
    if (in_file != nullptr && !in_file->c_declared_only) {
        return {};
    }

    // The modules its imports reach at any depth: those of the import cycles whose types headers its C includes.
    std::vector<const Module *> reached{&module};

    for (size_t i = 0; i < reached.size(); i++) {
        for (const auto &[spelling, sym] : reached[i]->scope.symbols) {
            if (TagInfo *tag = own_c_tag(types, *sym, kind, name)) {
                return {tag, sym.get()};
            }
        }

        for (const Import &import : reached[i]->imports.imports) {
            if (import.target != nullptr && std::ranges::find(reached, import.target) == reached.end()) {
                reached.push_back(import.target);
            }
        }
    }

    return {};
}

bool generated_c_name(const Program &program, std::string_view name) {
    bool generated = false;
    bool cove_type = false;

    for (const Symbol *sym : printed_symbols(program)) {
        bool results = sym->kind == SymbolKind::Function && sym->decl->group->base->kind == TypeKind::Results;
        generated = generated || ((sym->is_generic() || results) && name.starts_with(sym->c_name + "__"));
        cove_type = cove_type || (sym->is_type() && sym->c_name == name);
    }

    return generated && !cove_type;
}

Symbol *lookup_exported(const Module &from, const Module &target, const std::string &name, const Loc &loc) {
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

    if (found[0]->is_static && from.is_test_file) {
        for (const auto &[own_name, own] : target.scope.symbols) {
            own->is_reached |= own->is_static && (own.get() == found[0] || found[0]->is_generic());
        }
    } else if (found[0]->is_static) {
        bool constant = found[0]->is_constexpr_object();
        error(loc, "'" + name + "' is static in module '" + target.name + "'" +
                       (constant ? ", as a file-scope 'constexpr' object is in C (C23 6.2.2)" : ""));

        return nullptr;
    }

    return found[0];
}

Symbol *lookup_module_level(const Module &module, std::span<const Ident> reference) {
    const ModuleScope &scope = module.scope;
    const std::string &first = reference[0].name;

    if (reference.size() == 1) {
        if (auto ambiguous = scope.ambiguous_imports.find(first); ambiguous != scope.ambiguous_imports.end()) {
            error(reference[0].loc, "'" + first + "' is ambiguous: modules '" + ambiguous->second[0]->module->name +
                                        "' and '" + ambiguous->second[1]->module->name + "', which this file reaches "
                                        "through imports with '*', both declare it (spec 2.5)");
        }

        return find_unqualified(scope, first);
    }

    auto binding = scope.module_bindings.find(first);

    if (binding == scope.module_bindings.end()) {
        return nullptr;
    }

    return lookup_exported(module, *binding->second, reference[1].name, reference[1].loc);
}

Symbol *lookup_trait(const Module &module, std::span<const Ident> reference, const Loc &loc) {
    Symbol *sym = lookup_module_level(module, reference);
    std::string spelling = reference.size() == 1 ? reference[0].name : reference[0].name + "::" + reference[1].name;

    if (sym == nullptr) {
        // An ambiguous `*` name has been reported by lookup_module_level (spec 2.5).
        if (reference.size() == 1 && !module.scope.ambiguous_imports.contains(spelling)) {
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

Symbol *lookup_trait_path(const Module &module, const NamePath &path) {
    if (reference_length(module, path.segments) != path.segments.size()) {
        error(path.loc(), "'" + path.spelling() + "' does not name a trait (spec 3)");

        return nullptr;
    }

    return lookup_trait(module, path.segments, path.loc());
}

Symbol *struct_behind(Symbol &sym) {
    Symbol *end = chain_end(sym);

    return end->kind == SymbolKind::Tag && end->tag_kind == TagKind::Struct ? end : nullptr;
}

const CName *c_typedef_name(const Module &module, std::span<const Ident> reference) {
    const std::string &name = reference.back().name;
    auto binding = module.scope.module_bindings.find(reference[0].name);
    bool qualified = reference.size() > 1;

    if (reference.size() > 2 || (qualified && binding == module.scope.module_bindings.end())) {
        return nullptr;
    }

    // A name `*` imports make ambiguous is Cove's, which lookup_module_level reports (spec 2.5).
    bool has_cove = qualified ? !exported_declarations(*binding->second, name).empty()
                              : find_unqualified(module.scope, name) != nullptr ||
                                    module.scope.ambiguous_imports.contains(name);

    // Unqualified, a typedef the module's C file declares but does not make visible binds too, with a warning (spec 2.4).
    const CDeclarations *c = qualified                       ? &binding->second->c_exported
                             : module.c_visible.has(name) ? &module.c_visible
                                                           : find_in_c_file(module, name).entry;

    if (has_cove || c == nullptr) {
        return nullptr;
    }

    auto found = c->typedefs.find(name);

    return found != c->typedefs.end() ? &found->second : nullptr;
}

const SemType *c_typedef_type(const Module &module, std::span<const Ident> reference) {
    const CName *c = c_typedef_name(module, reference);

    return c != nullptr ? c->type : nullptr;
}

TagInfo *c_typedef_struct(const Module &module, std::span<const Ident> reference) {
    const SemType *type = c_typedef_type(module, reference);
    bool is_struct = type != nullptr && type->kind == SemKind::Tag && type->tag->kind == TagKind::Struct;

    return is_struct && type->quals == 0 ? type->tag : nullptr;
}

const SemType *impl_head_type(const Module &module, const Type &type, TypeTable &types) {
    std::vector<const Symbol *> expanding;

    return head_type(module, type, types, expanding);
}

const SemType *impl_head_type(const Module &module, const NamePath &path, TypeTable &types) {
    std::vector<const Symbol *> expanding;

    return named_head_type(module, path, types, expanding);
}

const SemType *typedef_head_type(const Symbol &typedef_sym, TypeTable &types) {
    std::vector<const Symbol *> expanding;

    return typedef_type(typedef_sym, types, expanding);
}

TagInfo *c_struct_behind(Symbol &sym, const TypeTable &types) {
    Symbol *end = chain_end(sym);
    const Type *base = end->kind == SymbolKind::Typedef ? plain_base(*end) : nullptr;

    if (base == nullptr || base->kind == TypeKind::Named) {
        return base == nullptr ? nullptr : c_typedef_struct(*end->module, base->name.segments);
    }

    const std::string &tag = base->tag->name.segments[0].name;
    bool names_c = !base->tag->name.is_qualified() && find_unqualified(end->module->scope, tag) == nullptr;

    if (!names_c) {
        return nullptr;
    }

    TagInfo *in_file = c_tag_in(*end->module, TagKind::Struct, tag);

    return in_file != nullptr ? in_file : types.find_c_tag(TagKind::Struct, tag);
}

} // namespace cove
