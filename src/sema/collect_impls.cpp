// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <algorithm>
#include <memory>

#include "sema/collect_internal.h"
#include "sema/fixes.h"
#include "sema/lookup.h"
#include "support/diag.h"

// Declaration collection for impl blocks (spec 3): resolves each impl's struct, which may be a C struct (spec 3.7) or a
// generic struct, for a generic impl or an impl on one instance (spec 8.6), a family of vector or matrix types (spec
// 8.6), or its built-in or pointer type (spec 3.8), and trait, gives every impl function a symbol and its mangled name
// (spec 3.6), and checks the program-wide rules that need no types: unique inherent names (spec 3.2), one impl per type
// per trait (spec 3.3) and the orphan rule (spec 3.5). Trait conformance needs types and is checked by the type
// checker.

namespace cove {

namespace {

/**
 * The symbol of C struct `tag` (spec 3.7), made by the first impl that names it: named and spelled in the generated C
 * as its header names it (`struct tm`, `div_t`), however impls spell it, which every module whose C file declares the
 * struct can use.
 */
Symbol &c_struct_symbol(Program &program, TagInfo &tag, const Loc &loc) {
    auto [entry, is_new] = program.impls.c_structs.try_emplace(&tag);
    Symbol &sym = entry->second;

    if (is_new) {
        sym.kind = SymbolKind::Tag;
        sym.name = tag.name();
        sym.c_name = tag.name();
        sym.loc = loc;
        program.types.attach_symbol(tag, sym);
    }

    if (is_new && tag.c_declared_only) {
        program.impls.declared_c_structs.emplace(tag.name(), &sym);
    }

    return sym;
}

/**
 * The symbol of `type`, an instance, built-in or pointer type an impl names (spec 3.8, 8.6), made by the first impl
 * that names it, as c_struct_symbol makes a C struct's: named as messages name the type (`struct Stack<int>`) and
 * spelled as C spells it.
 */
Symbol &type_symbol(Program &program, const SemType *type, const Loc &loc) {
    auto [entry, is_new] = program.impls.type_symbols.try_emplace(mangled_type(type));
    Symbol &sym = entry->second;
    program.impls.type_symbols_nesting = std::max<size_t>(program.impls.type_symbols_nesting, type->nesting);

    if (is_new) {
        sym.kind = SymbolKind::Tag;
        sym.name = describe_type(type);
        sym.c_name = c_type_spelling(type);
        sym.loc = loc;
        sym.type = type;
    } else if (sym.type != type) {
        // Only a type named like part of a mangled form gives two types one form (spec 8.5).
        error(loc, "'" + describe_type(type) + "' has the C name form '" + entry->first + "' of '" + sym.name +
                       "', so their impls' functions would share C names (spec 8.5)");
        note(sym.loc, "'" + sym.name + "' gets it in this impl");
    }

    return sym;
}

/**
 * The type a family impl's head names, `T<3>` in `impl<T: ops::Float> T<3>` (spec 8.6): the innermost type of
 * `impl.type`, through pointers, when it is an unqualified name with a lane count that names one of the impl's type
 * parameters; else null.
 */
const Type *family_head(const ImplDecl &impl) {
    const Type *head = impl.type;

    while (head != nullptr && head->kind == TypeKind::Pointer) {
        head = head->base;
    }

    bool named = head != nullptr && head->kind == TypeKind::Named && !head->lanes.name.empty() &&
                 head->name.segments.size() == 1;
    bool parameter = named && std::ranges::any_of(impl.type_params, [&](const TypeParam &param) {
        return param.name.name == head->name.segments[0].name;
    });

    return parameter ? head : nullptr;
}

/**
 * The symbol of the family `head` names, `T<3>` or `T<4,4>`, made by the first impl on it (spec 8.6). A count it
 * cannot read is 0, so such a family never matches a real type; the checker reports the head.
 */
Symbol &family_symbol(Program &program, const Type &head) {
    static constexpr long long MAX_COUNT = 255;  // a SemType's lane count is a uint8_t
    auto count = [](const Ident &text) {
        return static_cast<uint8_t>(std::clamp(decimal_count(text.name), 0LL, MAX_COUNT));
    };
    TypeTable &types = program.types;
    auto shaped = [&](const SemType *lane) {
        const SemType *column = types.vector(lane, count(head.lanes));

        return head.columns.name.empty() ? column : types.matrix(column, count(head.columns));
    };
    auto [entry, is_new] = program.impls.families.try_emplace(family_key(shaped(types.builtin(BuiltinKind::Float))));
    Family &family = entry->second;

    // The type is built from the entry's own lane, since type_param interns by the parameter's address.
    if (is_new) {
        family.lane.name.name = "T";
        family.symbol.kind = SymbolKind::Tag;
        family.symbol.type = shaped(types.type_param(family.lane));
        family.symbol.name = describe_type(family.symbol.type);
        family.symbol.loc = head.loc;
    }

    return family.symbol;
}

/** Report an impl head of `generic` that neither lists its type parameters in order nor names one instance (8.6). */
void report_generic_impl_head(const NamePath &target, const Symbol &generic) {
    std::string params;
    std::string ints;

    for (const TypeParam &param : *generic.type_params()) {
        params += (params.empty() ? "" : ", ") + param.name.name;
        ints += ints.empty() ? "int" : ", int";
    }

    error(target.loc(), "an impl of generic struct '" + generic.name + "' is written 'impl<" + params + "> " +
                            generic.name + "<" + params + ">', with the struct's type parameters in order and " +
                            "after them only parameters their bounds decide, or names one instance, as in 'impl " +
                            generic.name + "<" + ints + ">' (spec 8.6)");
}

/**
 * The symbol an impl of the generic struct `generic` attaches to (spec 8.6): the generic's for `impl<T> S<T>`, with
 * S's type parameters in order and after them any its bounds decide, else the type symbol of the one instance an impl
 * such as `impl S<int>` names. Reports and returns null for any other head.
 */
Symbol *generic_impl_type(Program &program, const Module &module, const ImplDecl &impl, Symbol &generic) {
    const NamePath &target = impl.target;
    const std::vector<Type *> &args = target.type_args;
    size_t count = generic.type_params()->size();
    size_t least = required_type_args(*generic.type_params());  // an instance's head may stop before the defaults
    // Parameters after the struct's are those their bounds decide, which the checker checks (spec 8.6).
    bool in_order = impl.type_params.size() >= count && args.size() == count;

    for (size_t i = 0; in_order && i < count; i++) {
        const NamePath &name = args[i]->name;
        in_order = args[i]->kind == TypeKind::Named && args[i]->quals == 0 && !name.is_qualified() &&
                   name.type_args.empty() && name.segments[0].name == impl.type_params[i].name.name;
    }

    if (impl.type_params.empty() && args.size() >= least && args.size() <= count) {
        HeadProblem problem;
        const SemType *type = impl_head_type(module, target, program.types, &problem);

        if (type == nullptr && !problem.why.empty()) {
            error(problem.loc, "this impl's head " + problem.why + " (spec 8.6)");
        }

        return type != nullptr ? &type_symbol(program, type, target.loc()) : nullptr;
    }

    if (!in_order) {
        report_generic_impl_head(target, generic);

        return nullptr;
    }

    return &generic;
}

/**
 * True if an impl may attach to `type` as a type with no module (spec 3.8): an unqualified built-in arithmetic type
 * but a complex or bit-precise one, a vector or matrix type (spec 7.11, 7.17), or an unqualified pointer to one, to
 * `void` or to a struct, through any number of pointers.
 */
bool allowed_type(const SemType *type) {
    if (type == nullptr || type->quals != 0) {
        return false;
    }

    const SemType *base = type;

    while (base->kind == SemKind::Pointer) {
        base = base->base;
    }

    bool to_struct = base->kind == SemKind::Tag && base->tag->kind == TagKind::Struct;

    bool arithmetic = base->kind == SemKind::Builtin && is_arithmetic(base) && !is_complex(base) && !is_bit_int(base);

    return (base != type && (to_struct || is_void(base))) || arithmetic || base->kind == SemKind::Vector ||
           base->kind == SemKind::Matrix;
}

/**
 * Resolve an impl's struct (spec 3): a struct declared in a Cove module, or a C struct named by a C typedef, a Cove
 * typedef of one or `struct X` (spec 3.7); or a built-in or pointer type, written as a type name or named by a
 * typedef, whose symbol is in ImplTable::type_symbols (spec 3.8); or a family, `T<3>` (spec 8.6). Reports and returns
 * null otherwise. Sets `impl.head` to the module-level symbol the head's name names.
 */
Symbol *resolve_impl_struct(Program &program, const Module &module, ImplDecl &impl) {
    const NamePath &path = impl.target;

    const Type *family = family_head(impl);

    if (family != nullptr && (family != impl.type || family->quals != 0 || impl.type_params.size() != 1)) {
        error(impl.loc, "an impl on a family of vector or matrix types is written 'impl<T: ops::Float> T<3>' or "
                        "'impl<T: ops::Float> T<3,3>': one type parameter, as the unqualified lane type, and no "
                        "pointer (spec 8.6)");

        return nullptr;
    }

    if (family != nullptr) {
        return &family_symbol(program, *family);
    }

    if (impl.type != nullptr) {
        const SemType *type = impl_head_type(module, *impl.type, program.types);

        if (allowed_type(type)) {
            const Type *head = impl.type;

            // The symbol is placed at the head's type name, as an instance head's is.
            while (head->kind == TypeKind::Pointer) {
                head = head->base;
            }

            return &type_symbol(program, type, head->loc);
        }

        error(impl.loc, "impl blocks attach to structs, to unqualified built-in arithmetic types such as 'int' but "
                        "'bitint' and 'complex' ones, to vector types, and to unqualified pointer types such as "
                        "'const char *' (spec 3.8, 7.11)");

        return nullptr;
    }

    if (reference_length(module, path.segments) != path.segments.size()) {
        error(path.loc(), "'" + path.spelling() + "' does not name a struct (spec 3)");

        return nullptr;
    }

    bool is_tag = impl.target_is_tag;
    std::string spelling = (is_tag ? "struct " : "") + path.segments.back().name;
    TagInfo *c_struct = is_tag ? nullptr : c_typedef_struct(module, path.segments);
    const SemType *c_type = is_tag || c_struct != nullptr ? nullptr : c_typedef_type(module, path.segments);
    Symbol *sym = c_struct != nullptr || c_type != nullptr
                      ? nullptr
                      : lookup_module_level(module, path.segments, NameUse::Struct);
    bool typedef_head = !is_tag && sym != nullptr && sym->kind == SymbolKind::Typedef && path.type_args.empty();
    const SemType *instance = typedef_head ? typedef_head_type(*sym, program.types) : nullptr;

    // A typedef of an instance names that instance, as `impl Box<int>` does (spec 8.6).
    if (instance != nullptr && instance->kind == SemKind::Tag && !instance->tag->type_args.empty() &&
        instance->quals == 0) {
        impl.head = sym;

        return &type_symbol(program, instance, path.loc());
    }

    impl.head = sym != nullptr && (!is_tag || sym->kind == SymbolKind::Tag) ? sym : nullptr;
    Symbol *target = sym != nullptr && (!is_tag || sym->kind == SymbolKind::Tag) ? struct_behind(*sym) : nullptr;
    // A name `*` imports make ambiguous, reported by lookup_module_level, is neither unknown nor a C struct (spec 2.5).
    bool ambiguous = !path.is_qualified() && module.scope.ambiguous_imports.contains(path.segments[0].name);

    if (is_tag && sym == nullptr && !path.is_qualified() && !ambiguous) {
        const std::string &name = path.segments[0].name;
        TagInfo *in_file = c_tag_in(module, TagKind::Struct, name);
        // Where the module's C file does not define the tag, the Cove type its generated C defines under that name.
        Symbol *owner = printed_c_tag(module, program.types, TagKind::Struct, name).owner;
        Symbol *behind = owner != nullptr ? struct_behind(*owner) : nullptr;

        if (owner != nullptr && behind == nullptr) {
            error(path.loc(), "'" + spelling + "' is the struct typedef '" + owner->name + "' declares without a tag, " +
                                  "which an impl cannot name; give the struct a tag (spec 3)");
        }

        if (owner != nullptr) {
            impl.head = owner;
            impl.target.by_c_name = true;

            return behind;
        }

        c_struct = in_file != nullptr ? in_file : program.types.find_c_tag(TagKind::Struct, name);
    } else if (!is_tag && sym != nullptr && target == nullptr) {
        c_struct = c_struct_behind(*sym, program.types);
    }

    if (c_struct != nullptr) {
        return &c_struct_symbol(program, *c_struct, path.loc());
    }

    // A C or Cove typedef of a built-in or pointer type, such as `size_t` (spec 3.8); a name is looked up once, above.
    bool cove_typedef = target == nullptr && !is_tag && sym != nullptr && path.type_args.empty();
    const SemType *type = c_type != nullptr ? c_type
                          : cove_typedef    ? impl_head_type(module, path, program.types)
                                            : nullptr;

    if (allowed_type(type)) {
        return &type_symbol(program, type, path.loc());
    }

    if (target == nullptr && (sym != nullptr || c_type != nullptr)) {
        error(path.loc(), "'" + path.spelling() + "' is not a struct; impl blocks attach functions to structs (spec 3)");
    } else if (target == nullptr && !path.is_qualified() && !ambiguous) {
        error(path.loc(), "unknown struct '" + spelling + "' in impl; impl blocks need a struct declared in a Cove "
                          "module or a C header (spec 3)");
        suggest_spelling(module, path.segments[0], {}, [&](const std::string &meant) {
            return !is_tag && names_use(module, meant, NameUse::Struct);
        });
    }

    return target;
}

/**
 * Spec 3.5: a trait impl lives in the module that declares the type or the one that declares the trait; an instance's
 * generic stands in for it (spec 8.6). A C struct, built-in or pointer type belongs to no module, so any module may
 * implement a trait for one (spec 3.7, 3.8).
 */
bool check_orphan_rule(const Module &module, const ImplDecl &impl, const Symbol &type, const Symbol &trait) {
    const Symbol &declared = type.type != nullptr && type.type->kind == SemKind::Tag ? *type.type->tag->sym : type;

    if (declared.is_c_struct() || &module == declared.module || &module == trait.module) {
        return true;
    }

    error(impl.loc, "impl of trait '" + trait.name + "' for '" + type.name + "' must be in module '" +
                        declared.module->name + "', which declares '" + declared.name + "', or in module '" +
                        trait.module->name + "', which declares '" + trait.name + "' (orphan rule, spec 3.5)");

    return false;
}

/**
 * Spec 3.3: report a second impl of the same trait for the same type, a C struct's of its declared-only twin or, for
 * that twin, of any C struct of its kind and name included, as C counts them one type (C23 6.2.7).
 */
bool implements_already(const ImplTable &table, const ImplDecl &impl, const Symbol &type, const Symbol &trait) {
    // Collection has not added shared functions yet, so an entry holds its symbol's own impls.
    auto own_impl = [&](const Symbol &owner) -> const ImplInfo * {
        auto found = table.by_owner.find(&owner);
        const TraitFunctions *entry = found != table.by_owner.end() ? found->second.implemented(trait) : nullptr;

        return entry != nullptr ? entry->impl : nullptr;
    };
    const ImplInfo *previous = own_impl(type);
    auto declared = type.is_c_struct() ? table.declared_c_structs.find(type.name) : table.declared_c_structs.end();
    const Symbol *twin_of = declared != table.declared_c_structs.end() ? declared->second : nullptr;

    for (const auto &[tag, twin] : table.c_structs) {
        bool twins = twin_of == &type || twin_of == &twin;
        bool pair = twin_of != nullptr && &twin != &type && twin.name == type.name && twins;
        previous = previous == nullptr && pair ? own_impl(twin) : previous;
    }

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
 * the impl's module and T as the impl writes it stand for the path of T (spec 3.7), and for an instance, a built-in or
 * a pointer type the impl's module and the type's mangled form (spec 3.8, 8.6).
 */
std::string impl_function_c_name(const ImplInfo &info, const Decl &decl) {
    if (std::string exported = export_name(decl.group->attrs, decl.attrs); !exported.empty()) {
        return exported;
    }

    const SemType *own = info.type->type;
    std::string type = own != nullptr ? mangled_type(own) : info.decl->target.segments.back().name;
    std::erase(type, '<');  // a family's `<T>_x3` is `T_x3`
    std::erase(type, '>');
    std::string name = (info.type->is_c_struct() ? info.module->mangle_prefix + "__" + type : symbol_path(*info.type)) +
                       "__";

    if (info.trait != nullptr) {
        name += symbol_path(*info.trait) + "__";
    }

    return name + decl.name.name;
}

/** The function already defined under `decl`'s name where it would clash (spec 3.2, 3.3), or null. */
const Symbol *clashing_function(const ImplInfo &info, const TypeFunctions &functions, const Decl &decl) {
    const std::string &name = decl.name.name;

    // Inherent names are unique across both kinds (spec 3.2).
    for (const auto *names : info.trait == nullptr ? std::initializer_list{&functions.methods, &functions.statics}
                                                   : std::initializer_list{&info.defined}) {
        if (auto it = names->find(name); it != names->end()) {
            return it->second;
        }
    }

    return nullptr;
}

/** Give one impl function its symbol and C name, unless its name clashes (spec 3.2, 3.3). */
void add_impl_function(Module &module, ImplInfo &info, TypeFunctions &functions, Decl &decl) {
    const std::string &name = decl.name.name;

    if (const Symbol *previous = clashing_function(info, functions, decl)) {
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
    info.defined[name] = raw;

    if (info.trait == nullptr) {
        (decl.has_self ? functions.methods : functions.statics)[name] = raw;
    }

    decl.sym = raw;
}

/** Register one impl block (spec 3.2, 3.3, 3.5). */
void collect_impl(Program &program, Module &module, ImplDecl &impl) {
    ImplTable &table = program.impls;
    Symbol *type = resolve_impl_struct(program, module, impl);
    Symbol *trait = impl.is_trait_impl() ? lookup_trait_path(program, module, impl.trait) : nullptr;

    if (type == nullptr || (impl.is_trait_impl() && trait == nullptr)) {
        return;
    }

    if (!type->is_generic() && !is_family(*type) && (!impl.type_params.empty() || !impl.target.type_args.empty())) {
        std::string what = impl.type_params.empty() ? "it takes no type arguments (spec 8.3)"
                                                    : "its impl takes no type parameters (spec 8.6)";
        error(impl.type != nullptr ? impl.loc : impl.target.loc(), "'" + type->name + "' is not generic, so " + what);

        return;
    }

    type = type->is_generic() ? generic_impl_type(program, module, impl, *type) : type;

    if (type == nullptr) {
        return;
    }

    impl.target.sym = type;
    impl.trait.sym = trait;
    const OperatorTrait *operators = trait != nullptr ? find_operator_trait(*trait) : nullptr;

    if (trait != nullptr && is_float_trait(*trait)) {
        error(impl.loc, "'" + type->name + "' takes no impl of 'Float' from std::ops: only 'float' and 'double' "
                        "satisfy it (spec 8.8)");

        return;
    }

    // C defines the operators of arithmetic and pointer types (spec 3.8, 8.8).
    if (operators != nullptr && type->type != nullptr && type->type->kind != SemKind::Tag) {
        error(impl.loc, "'" + type->name + "' takes no impl of '" + trait->name + "' from std::ops: C defines its " +
                            "operators (spec 3.8, 8.8)");

        return;
    }

    if (trait != nullptr && (!check_orphan_rule(module, impl, *type, *trait) || implements_already(table, impl, *type, *trait))) {
        return;
    }

    TypeFunctions &functions = table.by_owner[type];
    ImplInfo &info = table.all.emplace_back();
    info.decl = &impl;
    info.module = &module;
    info.type = type;
    info.trait = trait;

    for (DeclGroup *item : impl.items) {
        if (item->kind == GroupKind::Declarations) {
            add_impl_function(module, info, functions, *item->decls.front());
        }
    }

    functions.impls.push_back(&info);

    if (trait != nullptr) {
        functions.traits.push_back(TraitFunctions{.impl = &info, .functions = info.defined});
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

    add_shared_functions(program.impls, program.types);
}

} // namespace cove
