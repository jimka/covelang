// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "sema/lookup.h"

#include <algorithm>
#include <unordered_set>

#include "sema/collect.h"
#include "sema/fixes.h"
#include "sema/index.h"
#include "sema/module_names.h"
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

    Symbol *target = lookup_module_level(module, segments, NameUse::Type);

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
 * the program defines, or, once names are `bound`, the one C declares there; or null, with why in `problem`.
 */
const SemType *struct_reference_type(const Module &module, const TagDecl &tag, TypeTable &types, bool bound,
                                     HeadProblem &problem) {
    const NamePath &name = tag.name;

    // What resolution bound the tag to, a Cove type by its C name and a typedef's tag included (printed_c_tag).
    if (name.c_tag != nullptr) {
        return types.tag_type(*name.c_tag);
    }

    bool named_here = name.sym == nullptr && reference_length(module, name.segments) == name.segments.size();
    Symbol *sym = name.sym != nullptr ? name.sym
                  : named_here        ? lookup_module_level(module, name.segments, NameUse::Type)
                                      : nullptr;

    if (sym != nullptr && sym->kind == SymbolKind::Tag && !sym->is_generic()) {
        return types.tag_type(types.tag_for_symbol(*sym));
    }

    if (sym == nullptr && !name.is_qualified()) {
        const std::string &spelled = name.segments[0].name;
        TagInfo *in_file = c_tag_in(module, tag.kind, spelled);
        TagInfo *cove = printed_c_tag(module, types, tag.kind, spelled).tag;
        TagInfo *c_tag = cove != nullptr ? cove : in_file != nullptr ? in_file
                          // Once names are bound, a tag nothing declares is C's too (Checker::lower_tag).
                          : bound              ? &types.c_tag(tag.kind, spelled)
                                               : types.find_c_tag(tag.kind, spelled);

        if (c_tag != nullptr) {
            return types.tag_type(*c_tag);
        }
    }

    // lookup_module_level reports `m::name` and a name `*` imports make ambiguous (spec 2.5).
    bool reported = named_here && sym == nullptr &&
                    (name.is_qualified() || module.scope.ambiguous_imports.contains(name.spelling()));
    std::string spelling = "'" + std::string(tag_keyword(tag.kind)) + " " + name.spelling() + "'";
    bool generic_tag = sym != nullptr && sym->kind == SymbolKind::Tag;  // a plain tag was returned above
    problem = {name.loc(), reported      ? ""
                           : generic_tag ? "names " + spelling + ", a generic struct, without its type arguments"
                           : sym != nullptr ? "names " + spelling + ", but '" + name.spelling() + "' is no struct, "
                                                                    "union or enum"
                           : named_here     ? "names " + spelling + ", which is neither a Cove type this file sees by "
                                                                    "that name nor a tag a C file or header declares"
                                            : "names " + spelling + ", which is not a module-level name of a module "
                                                                    "this file imports"};

    return nullptr;
}

// What `the impl's head` or `the default of …` names when it is no type either takes (spec 8.2, 8.6).
constexpr const char *UNTAKEN_FORM = "names a type that neither a default nor an impl on one instance takes: only "
                                     "built-in types other than bit-precise ones, structs, unions and enums, "
                                     "instances, pointers to these, Cove typedefs of them and C typedefs";

/** A Cove typedef or a type-parameter default that head_type reads inside another type. */
struct Reading {
    const void *what;  // the typedef's Decl or the default's TypeParam
    std::string name;  // as messages name it: "typedef 'A'", "the default of type parameter 'U' of 'S'"
    Loc loc;           // where the one outside it takes it; for a cycle's first, where it is met again
};

// What a name before `::` names when no impl can be on it (spec 3.4).
constexpr const char *UNTAGGED = "names a struct, union or enum declared without a tag or at block scope, which no "
                                 "impl can be on and no type argument can be";
constexpr const char *TYPEOF_EXPRESSION = "names 'typeof' of an expression, whose type Cove knows only after it has "
                                          "resolved names";

/** One impl_head_type's reading: what it is inside, outermost first, the cycle it met and why it read no type. */
struct HeadRead {
    explicit HeadRead(const Loc &loc, bool bound = false) : bound(bound), problem{loc, UNTAKEN_FORM} {}

    bool bound;  // reading for bound_type, once names are bound, also the kinds of type heads and defaults refuse
    std::vector<Reading> inside;
    std::vector<Reading> cycle;  // from the one met again to the innermost; empty for none
    size_t cycle_start = 0;      // the depth of cycle's first in `inside`
    HeadProblem problem;
};

/** Start reading `what`, taken at `loc`; false if it is read already, so that it leads back to itself (the cycle). */
bool enter(HeadRead &read, const void *what, const std::string &name, const Loc &loc) {
    auto met = std::ranges::find(read.inside, what, &Reading::what);

    if (met == read.inside.end()) {
        read.inside.push_back({what, name, loc});

        return true;
    }

    if (read.cycle.empty()) {
        read.cycle.assign(met, read.inside.end());
        read.cycle[0].loc = loc;
        read.cycle_start = static_cast<size_t>(met - read.inside.begin());
    }

    return false;
}

/**
 * Stop reading the innermost. If the cycle passes through it, the clause saying so, "leads back to itself through X and
 * Y, an endless type", with `loc` set to where it takes the next, the cycle ending with its first; else empty.
 */
std::string leave(HeadRead &read, Loc &loc) {
    size_t depth = read.inside.size() - 1;
    read.inside.pop_back();

    if (read.cycle.empty() || depth < read.cycle_start) {
        return "";
    }

    size_t at = depth - read.cycle_start;
    size_t count = read.cycle.size();
    std::string through;

    for (size_t i = 1; i < count; i++) {
        through += (i == 1 ? " through " : i + 1 == count ? " and " : ", ") + read.cycle[(at + i) % count].name;
    }

    loc = read.cycle[(at + 1) % count].loc;

    if (at == 0) {
        read.cycle.clear();
    }

    return "leads back to itself" + through + ", an endless type";
}

const SemType *head_type(const Module &module, const Type &type, TypeTable &types, HeadRead &read);
const SemType *named_head_type(const Module &module, const NamePath &path, TypeTable &types, HeadRead &read);

/** head_type of a kind of type that heads and defaults refuse, for a name before `::` (bound_type). */
const SemType *late_type(const Module &module, const Type &type, TypeTable &types, HeadRead &read) {
    const SemType *base = type.base != nullptr ? head_type(module, *type.base, types, read) : nullptr;

    switch (type.kind) {
    case TypeKind::Builtin:
        // The checker reports a width that is wrong, for which 1 stands here.
        return types.bit_int(type.builtin == BuiltinKind::UnsignedBitInt,
                             static_cast<uint32_t>(std::max(decimal_count(type.bitint_width->text), 1LL)));
    case TypeKind::Array:
        return base != nullptr ? types.array_of(base, std::nullopt, true) : nullptr;  // no impl reads the length
    case TypeKind::Function: {
        std::vector<const SemType *> params;

        for (const Param &param : type.params) {
            params.push_back(head_type(module, *param.type, types, read));
        }

        bool whole = base != nullptr && std::ranges::find(params, nullptr) == params.end();

        return whole ? types.function(base, std::move(params), type.variadic) : nullptr;
    }
    case TypeKind::AtomicSpecifier:
        return base != nullptr ? types.with_quals(base, QUAL_ATOMIC) : nullptr;
    case TypeKind::Macro:
        return type.macro_answer->type;
    case TypeKind::Typeof:
        base = type.typeof_type != nullptr ? head_type(module, *type.typeof_type, types, read) : nullptr;

        if (type.typeof_expr != nullptr) {
            read.problem = {type.loc, TYPEOF_EXPRESSION};
        }

        return base != nullptr && type.typeof_unqual ? types.without_quals(base) : base;
    case TypeKind::Tag:
        read.problem = {type.loc, UNTAGGED};
        break;
    case TypeKind::Named:
    case TypeKind::Pointer:
    case TypeKind::Inferred:
    case TypeKind::Results:
        break;
    }

    return nullptr;
}

/** impl_head_type of `type` inside `read`, which says why it is null. */
const SemType *head_type(const Module &module, const Type &type, TypeTable &types, HeadRead &read) {
    const SemType *base = nullptr;
    bool bit_int = type.builtin == BuiltinKind::BitInt || type.builtin == BuiltinKind::UnsignedBitInt;

    if (type.kind == TypeKind::Builtin && !bit_int) {
        base = types.builtin(type.builtin);
    } else if (type.kind == TypeKind::Pointer) {
        const SemType *pointee = head_type(module, *type.base, types, read);
        base = pointee != nullptr ? types.pointer_to(pointee) : nullptr;
    } else if (type.kind == TypeKind::Named) {
        base = named_head_type(module, type.name, types, read);
    } else if (type.kind == TypeKind::Tag && !type.tag->has_body && type.tag->name.local.tag == nullptr) {
        base = struct_reference_type(module, *type.tag, types, read.bound, read.problem);
    } else if (read.bound) {
        base = late_type(module, type, types, read);
    } else {
        read.problem = {innermost(&type)->loc, UNTAKEN_FORM};
    }

    base = base != nullptr ? types.with_quals(base, type.quals) : nullptr;
    std::string problem;

    // `impl float<4>`, `impl float<4,4>`; `impl float<5>` says why it is no vector (spec 7.11, 7.17).
    if (base != nullptr && !type.lanes.name.empty()) {
        base = type.columns.name.empty() ? vector_type(types, base, type.lanes.name, problem)
                                         : matrix_type(types, base, type, problem);
    }

    if (!problem.empty()) {
        error((type.columns.name.empty() ? type.lanes : type.columns).loc, problem);
        read.problem.why.clear();
    }

    return base;
}

/**
 * The type the Cove typedef `decl` of `module`, taken at `loc`, declares, transparent as in type arguments (spec 8.3):
 * its declared type, read in its own module, with its vector attribute applied (spec 7.11); null when it names no type
 * a head takes, or leads back to itself.
 */
const SemType *typedef_type(const Module &module, const Decl &decl, const Loc &loc, TypeTable &types,
                            HeadRead &read) {
    if (!enter(read, &decl, "typedef '" + decl.name.name + "'", loc)) {
        return nullptr;
    }

    const SemType *type = head_type(module, *decl.type, types, read);
    Loc next;
    std::string cycle = leave(read, next);
    const Attribute *vector = vector_attribute(decl.attrs);
    std::string problem;

    // A vector attribute that fails is the typedef's own error, as head_type reports lanes (spec 7.11).
    if (type != nullptr && vector != nullptr) {
        type = vector_attribute_type(types, *vector, type, problem);

        if (!problem.empty()) {
            error(vector->loc, problem);
            read.problem.why.clear();
        }
    }

    std::string why = cycle.empty() ? read.problem.why : cycle;

    // Any other failure is the problem of what takes the typedef, placed there, a cycle that starts at it included;
    // one inside a cycle still open is the problem of the default that closes it.
    if (type == nullptr && read.cycle.empty() && !why.empty()) {
        read.problem = {loc, "takes typedef '" + decl.name.name + "', which " + why};
    }

    return type;
}

/** How messages name the default of `param`, a type parameter of `generic`. */
std::string default_name(const TypeParam &param, const std::string &generic) {
    return "the default of type parameter '" + param.name.name + "' of '" + generic + "'";
}

/**
 * type_default inside `read`, taken at `loc`: read once, at its first use, and reported there, by its cause, if it
 * cannot be; null while it is read, which makes it lead back to itself.
 */
const SemType *read_default(const Module &module, TypeParam &param, const std::string &generic, const Loc &loc,
                            TypeTable &types, HeadRead &read) {
    std::string name = default_name(param, generic);

    if (param.default_read || !enter(read, &param, name, loc)) {
        return param.default_sem;
    }

    param.default_sem = head_type(module, *param.default_type, types, read);
    param.default_read = true;
    Loc at = read.problem.loc;
    std::string cycle = leave(read, at);
    const std::string &why = cycle.empty() ? read.problem.why : cycle;

    // An empty `why` is a cause reported already, as lookup_module_level reports `m::name`.
    if (param.default_sem == nullptr && !why.empty()) {
        error(at, name + " " + why + " (spec 8.2)");
    }

    return param.default_sem;
}

/** fill_type_defaults inside `read`, for a use at `loc`, where a default that cannot be read is the problem. */
bool fill_defaults(const Symbol &generic, std::vector<const SemType *> &args, const Loc &loc, TypeTable &types,
                   HeadRead &read) {
    std::vector<TypeParam> &params =
        generic.kind == SymbolKind::Tag ? generic.tag_def->type_params : generic.decl->type_params;

    for (size_t i = args.size(); i < params.size() && params[i].default_type != nullptr; i++) {
        args.push_back(read_default(*generic.module, params[i], generic.name, loc, types, read));

        if (args.back() == nullptr) {
            read.problem = {loc, "takes " + default_name(params[i], generic.name) + ", which has an error of its own"};

            return false;
        }
    }

    return args.size() == params.size();
}

/** impl_head_type of a named type inside `read`, as head_type has it. */
const SemType *named_head_type(const Module &module, const NamePath &path, TypeTable &types, HeadRead &read) {
    // What resolution bound the name to; at collection nothing is bound.
    if (path.local.type_param != nullptr) {
        return types.type_param(*path.local.type_param);
    }

    if (path.local.decl != nullptr && (path.local.decl->group->storage & STORAGE_TYPEDEF) != 0) {
        return typedef_type(module, *path.local.decl, path.loc(), types, read);
    }

    // Resolution has reported a local that is no type.
    if (path.local != LocalRef{}) {
        read.problem = {path.loc(), path.local.tag != nullptr ? UNTAGGED : ""};

        return nullptr;
    }

    if (path.c_decl != nullptr && (path.c_decl->kind == CKind::Typedef || path.c_decl->names_type)) {
        return path.c_decl->type;
    }

    bool named_here = path.sym == nullptr && reference_length(module, path.segments) == path.segments.size();
    const SemType *c_type = named_here && path.type_args.empty() ? c_typedef_type(module, path.segments) : nullptr;
    bool look_up = named_here && c_type == nullptr;  // a lookup of `m::name` reports a name m lacks
    Symbol *sym = path.sym != nullptr ? path.sym
                  : look_up           ? lookup_module_level(module, path.segments, NameUse::Type)
                                      : nullptr;
    std::string spelling = "'" + path.spelling() + "'";

    if (c_type != nullptr) {
        return c_type;
    }

    if (sym == nullptr) {
        // lookup_module_level reports `m::name` and a name `*` imports make ambiguous (spec 2.5).
        bool reported = look_up && (path.is_qualified() || module.scope.ambiguous_imports.contains(path.spelling()));
        read.problem = {path.loc(), reported    ? ""
                                    : named_here ? "names " + spelling + ", which is not a declared type"
                                                 : "names " + spelling + ", which is not a module-level name of a "
                                                                         "module this file imports"};

        return nullptr;
    }

    std::vector<const SemType *> args;

    for (const Type *arg : path.type_args) {
        args.push_back(head_type(module, *arg, types, read));

        if (args.back() == nullptr) {
            return nullptr;
        }
    }

    if (sym->kind == SymbolKind::Typedef && args.empty()) {
        return typedef_type(*sym->module, *sym->decl, path.loc(), types, read);
    }

    const std::vector<TypeParam> *params = sym->kind == SymbolKind::Tag ? sym->type_params() : nullptr;
    size_t given = args.size();

    if (sym->kind != SymbolKind::Tag && sym->kind != SymbolKind::Typedef) {
        // Resolution has reported a bound name (Resolver::resolve_type_name).
        read.problem = {path.loc(), read.bound ? "" : "names " + spelling + ", which is not a type"};
    } else if (params != nullptr ? given < required_type_args(*params) || given > params->size() : given > 0) {
        read.problem = {path.loc(), "gives " + spelling + " " + std::to_string(given) +
                                        (given == 1 ? " type argument" : " type arguments") + ", but it takes " +
                                        (params != nullptr ? expected_type_args(*params) : "none")};
    } else if (params == nullptr || fill_defaults(*sym, args, path.loc(), types, read)) {
        return types.tag_type(args.empty() ? types.tag_for_symbol(*sym) : types.instance_tag(*sym, std::move(args)));
    }

    return nullptr;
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

Symbol *exported_c_symbol(const Module &module, const std::string &name) {
    Symbol *found = exported_c_symbol(module, module, name);

    for (const Import &import : module.imports.imports) {
        found = found == nullptr && import.target != nullptr ? exported_c_symbol(module, *import.target, name) : found;
    }

    return found;
}

PrintedTag printed_c_tag(const Module &module, TypeTable &types, TagKind kind, const std::string &name) {
    TagInfo *in_file = c_tag_in(module, kind, name);

    // A definition of the module's C file wins.
    if (in_file != nullptr && !in_file->c_declared_only) {
        return {};
    }

    // The modules its imports reach at any depth: those of the import cycles whose types headers its C includes.
    for (const Module *reached : reached_modules(module)) {
        for (const auto &[spelling, sym] : reached->scope.symbols) {
            if (TagInfo *tag = own_c_tag(types, *sym, kind, name)) {
                return {tag, sym.get()};
            }
        }
    }

    return {};
}

std::vector<const Module *> reached_modules(const Module &module) {
    std::vector<const Module *> reached{&module};

    for (size_t i = 0; i < reached.size(); i++) {
        for (const Import &import : reached[i]->imports.imports) {
            if (import.target != nullptr && std::ranges::find(reached, import.target) == reached.end()) {
                reached.push_back(import.target);
            }
        }
    }

    return reached;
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

namespace {

/**
 * Whether the variable `sym` can be called: by its type or, before the checker has lowered it, by its declarator or a
 * typedef's, which does not tell for `auto`, `typeof` and a pointer to a typedef's function type.
 */
bool is_callable_variable(const Symbol &sym) {
    Symbol *target = sym.decl->sem == nullptr ? typedef_target(sym) : nullptr;
    const Decl *declared = target != nullptr ? chain_end(*target)->decl : sym.decl;  // null for a tag's
    const Type *type = declared != nullptr ? declared->type : nullptr;

    return is_callable(sym.decl->sem) ||
           (type != nullptr && type->kind == TypeKind::Pointer && type->base->kind == TypeKind::Function);
}

/** Whether what `c` declares as `name`, if anything, can stand where `use` is. */
bool can_stand(NameUse use, const CDeclarations &c, const std::string &name) {
    auto found = c_declared(c, name);

    // A function-like macro is only called, and no other one is.
    return found.has_value() && fits(use, found->first) &&
           (use == NameUse::Any || found->second->kind != CKind::Macro ||
            found->second->function_like == (use == NameUse::Callee));
}

} // namespace

bool can_stand(NameUse use, const Symbol &sym) {
    if (use == NameUse::Callee && sym.kind == SymbolKind::Variable) {
        return is_callable_variable(sym);
    }

    // A union has no impl.
    bool is_union = sym.kind == SymbolKind::Tag && sym.tag_kind == TagKind::Union;

    return fits(use, symbol_kind(sym)) && !(is_union && (use == NameUse::Struct || use == NameUse::Head));
}

bool names_use(const Module &module, const std::string &name, NameUse use) {
    const Symbol *sym = find_unqualified(module.scope, name);

    return sym != nullptr ? can_stand(use, *sym) : can_stand(use, module.c_visible, name);
}

bool exports_use(const Module &from, const Module &target, const std::string &name, NameUse use) {
    std::vector<Symbol *> found = exported_declarations(target, name);
    const Symbol *sym = found.empty() ? nullptr : found[0];

    return sym == nullptr ? can_stand(use, target.c_exported, name)
                          : found.size() == 1 && (!sym->is_static || from.is_test_file) && can_stand(use, *sym);
}

Symbol *lookup_exported(const Module &from, const Module &target, const std::string &name, const Loc &loc,
                        NameUse use) {
    std::vector<Symbol *> found = exported_declarations(target, name);

    if (found.empty()) {
        error(loc, "module '" + target.name + "' has no declaration named '" + name + "'");
        suggest_spelling(from, {name, loc}, {},
                         [&](const std::string &meant) { return exports_use(from, target, meant, use); });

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

Symbol *lookup_module_level(const Module &module, std::span<const Ident> reference, NameUse use) {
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

    return lookup_exported(module, *binding->second, reference[1].name, reference[1].loc, use);
}

Symbol *lookup_trait(const Program &program, const Module &module, std::span<const Ident> reference, const Loc &loc) {
    Symbol *sym = lookup_module_level(module, reference, NameUse::Trait);
    std::string spelling = reference.size() == 1 ? reference[0].name : reference[0].name + "::" + reference[1].name;

    if (sym == nullptr) {
        // An ambiguous `*` name has been reported by lookup_module_level (spec 2.5).
        if (reference.size() == 1 && !module.scope.ambiguous_imports.contains(spelling)) {
            error(loc, "unknown trait '" + spelling + "'");
            note_declaring_modules(program, module, reference[0], NameUse::Trait);
            suggest_spelling(module, reference[0], {},
                             [&](const std::string &meant) { return names_use(module, meant, NameUse::Trait); });
        }

        return nullptr;
    }

    if (sym->kind != SymbolKind::Trait) {
        error(loc, "'" + spelling + "' is not a trait");

        return nullptr;
    }

    return sym;
}

Symbol *lookup_trait_path(const Program &program, const Module &module, const NamePath &path) {
    if (path.segments.size() == 2 && !module.scope.module_bindings.contains(path.segments[0].name)) {
        error_unknown_module(program, module, path);

        return nullptr;
    }

    if (reference_length(module, path.segments) != path.segments.size()) {
        error(path.loc(), "'" + path.spelling() + "' does not name a trait (spec 3)");

        return nullptr;
    }

    return lookup_trait(program, module, path.segments, path.loc());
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

const SemType *impl_head_type(const Module &module, const Type &type, TypeTable &types, HeadProblem *problem) {
    HeadRead read(innermost(&type)->loc);
    const SemType *head = head_type(module, type, types, read);

    if (problem != nullptr) {
        *problem = read.problem;
    }

    return head;
}

const SemType *impl_head_type(const Module &module, const NamePath &path, TypeTable &types, HeadProblem *problem) {
    HeadRead read(path.loc());
    const SemType *head = named_head_type(module, path, types, read);

    if (problem != nullptr) {
        *problem = read.problem;
    }

    return head;
}

const SemType *typedef_head_type(const Symbol &typedef_sym, TypeTable &types) {
    HeadRead read{Loc{}};

    return typedef_type(*typedef_sym.module, *typedef_sym.decl, Loc{}, types, read);
}

const SemType *bound_type(const Module &module, const NamePath &head, TypeTable &types, HeadProblem &problem) {
    HeadRead read(head.loc(), true);
    const SemType *type = named_head_type(module, head, types, read);
    problem = read.problem;

    return type;
}

const SemType *type_default(const Module &module, TypeParam &param, const std::string &generic, TypeTable &types) {
    HeadRead read(innermost(param.default_type)->loc);

    return read_default(module, param, generic, Loc{}, types, read);
}

bool fill_type_defaults(const Symbol &generic, std::vector<const SemType *> &args, TypeTable &types) {
    HeadRead read{Loc{}};

    return std::ranges::find(args, nullptr) == args.end() && fill_defaults(generic, args, Loc{}, types, read);
}

size_t required_type_args(const std::vector<TypeParam> &params) {
    auto has_default = [](const TypeParam &param) { return param.default_type != nullptr; };

    return static_cast<size_t>(std::ranges::find_if(params, has_default) - params.begin());
}

std::string expected_type_args(const std::vector<TypeParam> &params) {
    size_t least = required_type_args(params);
    std::string most = std::to_string(params.size());

    return least == params.size() ? most + (least == 1 ? " type argument" : " type arguments")
                                  : std::to_string(least) + " to " + most + " type arguments";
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
