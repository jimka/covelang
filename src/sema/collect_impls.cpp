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
        program.impls.c_types.emplace_back(program.types.tag_type(tag), &sym);
    }

    return sym;
}

/**
 * The symbol of `type`, an instance, built-in or pointer type an impl names (spec 3.8, 8.6), made by the first impl
 * that names it, as c_struct_symbol makes a C struct's: named as messages name the type (`struct Stack<int>`) and
 * spelled as C spells it.
 */
Symbol &type_symbol(Program &program, const SemType *type, const Loc &loc) {
    type = type->plain;
    auto [entry, is_new] = program.impls.type_symbols.try_emplace(type);
    Symbol &sym = entry->second;

    if (is_new) {
        sym.kind = SymbolKind::Tag;
        sym.name = describe_type(type);
        sym.c_name = c_type_spelling(type);
        sym.loc = loc;
        sym.type = type;
    }

    if (is_new && type->c_tag) {
        program.impls.c_types.emplace_back(type, &sym);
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

    bool named = head != nullptr && head->kind == TypeKind::Named && !head->rare->lanes.name.empty() &&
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
        const SemType *column = types.vector(lane, count(head.rare->lanes));

        return head.rare->columns.name.empty() ? column : types.matrix(column, count(head.rare->columns));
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

/** The type that `named`, an instance or a type argument in an impl's head, names; null after an error (spec 8.6). */
const SemType *instance_head_type(Program &program, const Module &module, const auto &named) {
    HeadProblem problem;
    const SemType *type = impl_head_type(module, named, program.types, &problem);

    // An empty `why` is a cause reported already.
    if (type == nullptr && !problem.why.empty()) {
        error(problem.loc, "this impl's head " + problem.why + " (spec 8.6)");
    }

    return type;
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
        const SemType *type = instance_head_type(program, module, target);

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
 * The symbol an impl on `type` attaches to: a Cove struct's own, a C struct's (c_struct_symbol), or that of an instance
 * or an allowed_type (type_symbol); null for any other type, a qualified one included, and for null.
 */
Symbol *type_owner(Program &program, const SemType *type, const Loc &loc) {
    if (type == nullptr || type->quals != 0) {
        return nullptr;
    }

    bool is_tag = type->kind == SemKind::Tag;

    if (is_tag && type->tag->type_args.empty()) {
        TagInfo &tag = *type->tag;
        bool cove = tag.sym != nullptr && tag.sym->module != nullptr;

        return tag.kind != TagKind::Struct ? nullptr
               : cove                      ? tag.sym->module->scope.find_own(tag.sym->name)
                                           : &c_struct_symbol(program, tag, loc);
    }

    return is_tag || allowed_type(type) ? &type_symbol(program, type, loc) : nullptr;
}

/**
 * Report, by its cause, that an impl's head could not be read.
 *
 * @returns false if the head is only of a kind that no impl can be on, which the caller reports by what it takes.
 */
bool report_unread_head(const HeadProblem &problem, const char *rule) {
    // An empty `why` is a cause reported already.
    if (!problem.form && !problem.why.empty()) {
        error(problem.loc, "this impl's head " + problem.why + " (spec " + rule + ")");
    }

    return !problem.form;
}

/**
 * Resolve an impl's struct (spec 3): a struct by its own name or `struct X` (spec 3.7), a family, `T<3>` (spec 8.6),
 * or, for a type name written out and for a typedef, the symbol of its type (type_owner; spec 3.7, 3.8, 8.6). Reports
 * and returns null otherwise. Binds `impl.target` to the module-level symbol it names.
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

    HeadProblem problem;

    if (impl.type != nullptr) {
        const SemType *type = impl_head_type(module, *impl.type, program.types, &problem);
        Symbol *owner = type_owner(program, type, innermost(impl.type)->loc);

        if (owner == nullptr && (type != nullptr || !report_unread_head(problem, "3"))) {
            error(impl.loc, "impl blocks attach to structs, to unqualified built-in arithmetic types such as 'int' but "
                            "'bitint' and 'complex' ones, to vector types, and to unqualified pointer types such as "
                            "'const char *' (spec 3.8, 7.11)");
        }

        return owner;
    }

    if (reference_length(module, path.segments) != path.segments.size()) {
        error(path.loc(), "'" + path.spelling() + "' does not name a struct (spec 3)");

        return nullptr;
    }

    bool is_tag = impl.target_is_tag;
    std::string spelling = (is_tag ? "struct " : "") + path.segments.back().name;
    const NameMeaning found = lookup_module_level(module, path.segments, NameUse::Struct);
    bool c_type = !is_tag && found.c_type() != nullptr;
    Symbol *sym = found.sym();
    bool is_struct = sym != nullptr && sym->kind == SymbolKind::Tag && sym->tag_kind == TagKind::Struct;
    impl.target.import = found.import;
    impl.target.to = sym != nullptr && (!is_tag || sym->kind == SymbolKind::Tag) ? sym : nullptr;

    if (is_struct) {
        return sym;
    }

    if (is_tag && sym == nullptr && !path.is_qualified() && !found.reported) {
        const std::string &name = path.segments[0].name;
        TagInfo *in_file = c_tag_in(module, TagKind::Struct, name);
        // Where the module's C file does not define the tag, the Cove type its generated C defines under that name.
        Symbol *owner = printed_c_tag(module, TagKind::Struct, name);
        Symbol *behind = owner != nullptr && owner->kind == SymbolKind::Tag ? owner : nullptr;

        if (owner != nullptr && behind == nullptr) {
            error(path.loc(), "'" + spelling + "' is the struct typedef '" + owner->name + "' declares without a tag, " +
                                  "which an impl cannot name; give the struct a tag (spec 3)");
        }

        if (owner != nullptr) {
            impl.target.to = owner;
            impl.target.by_c_name = true;

            return behind;
        }

        if (TagInfo *c_struct = in_file != nullptr ? in_file : program.types.find_c_tag(TagKind::Struct, name)) {
            return &c_struct_symbol(program, *c_struct, path.loc());
        }
    }

    // A typedef, C's or Cove's, names its type's impls; the name of a type macro is an error (spec 3, 3.7, 3.8, 8.6).
    if (c_type || (!is_tag && sym != nullptr && sym->kind == SymbolKind::Typedef)) {
        const SemType *type = impl_head_type(module, path, program.types, &problem);
        Symbol *owner = type_owner(program, type, path.loc());
        const char *rule = path.type_args.empty() ? "3" : "8.6";

        if (owner != nullptr || (type == nullptr && report_unread_head(problem, rule))) {
            return owner;
        }
    }

    if (sym != nullptr || c_type || (path.is_qualified() && found.c != nullptr)) {
        error(path.loc(), "'" + path.spelling() + "' is not a struct; impl blocks attach functions to structs (spec 3)");
    } else if (!found.reported) {
        error(path.loc(), "unknown struct '" + spelling + "' in impl; impl blocks need a struct declared in a Cove "
                          "module or a C header (spec 3)");
        suggest_spelling(module, path.segments[0], {}, [&](const std::string &meant) {
            return !is_tag && names_use(module, meant, NameUse::Struct);
        });
    }

    return nullptr;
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
 * Report `info` when an earlier impl of its trait is for the same type (spec 3.3), which another C file's declaration
 * or definition of its tag also names (same_type, C23 6.2.7), or serves the same operands of its operator (spec 8.8).
 */
bool implements_already(Program &program, const ImplInfo &info, const OperatorTrait *operators) {
    auto trait = [](const ImplInfo &impl) {
        return "'" + impl.trait->name + (impl.other != nullptr ? "<" + describe_type(impl.other) + ">" : "") + "'";
    };
    const SemType *self = owner_type(program.types, *info.type);
    const SemType *other = info.other != nullptr ? info.other : self;

    for (const ImplInfo &before : program.impls.all) {
        const SemType *left = owner_type(program.types, *before.type);
        const SemType *right = before.other != nullptr ? before.other : left;
        bool same = before.trait == info.trait && same_type(left, self) && same_type(right, other);
        bool turned = before.trait == info.trait && same_type(left, other) && same_type(right, self);

        if (!same && !(turned && (before.both_orders || info.both_orders))) {
            continue;
        }

        std::string one = operators != nullptr && operators->compares ? "comparison" : "'[[commutative]]' one";
        bool again = same && (info.other == nullptr) == (before.other == nullptr);
        error(info.decl->loc,
              again ? "'" + info.type->name + "' already implements trait " + trait(info) + " (spec 3.3)"
                    : trait(info) + " for '" + describe_type(self) + "' and " + trait(before) + " for '" +
                          describe_type(left) + "' serve the same operands" +
                          (same ? "" : ": a " + one + " serves both orders") + " (spec 8.8)");
        note(before.decl->loc, "previous impl is here");

        return true;
    }

    return false;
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
    std::string name = (info.type->is_c_struct() ? info.module->mangle_prefix + "__" + type : symbol_path(*info.type)) +
                       "__";

    if (info.trait != nullptr) {
        name += symbol_path(*info.trait) + "__";
    }

    return name + decl.name.name + (info.other != nullptr ? "__" + mangled_type(info.other) : "");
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
void add_impl_function(Program &program, Module &module, ImplInfo &info, TypeFunctions &functions, Decl &decl) {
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

    if (!export_name(decl.group->attrs, decl.attrs).empty()) {
        program.exported_methods.insert(sym->c_name);
    }

    Symbol *raw = sym.get();
    module.scope.impl_functions.push_back(std::move(sym));
    info.defined[name] = raw;

    if (info.trait == nullptr) {
        (decl.has_self ? functions.methods : functions.statics)[name] = raw;
    }

    decl.sym = raw;
}

/**
 * The type of the right operand of `impl`, an impl of the operator trait `trait` for `type` and another (spec 8.8): the
 * first type argument it gives. Null after an error: one of the two must be a struct, and the impl in the module that
 * declares one of them, and the arguments must say more than the trait's defaults.
 */
const SemType *other_operand(Program &program, const Module &module, const ImplDecl &impl, const Symbol &type,
                             const Symbol &trait) {
    const SemType *self = owner_type(program.types, type);
    std::vector<const SemType *> args;

    if (!impl.type_params.empty()) {
        error(impl.loc, "an impl of '" + trait.name + "' for two types cannot be generic yet: write one for each " +
                            "instance, such as 'Pair<int>' (spec 8.8)");

        return nullptr;
    }

    for (const Type *arg : impl.trait.type_args) {
        const SemType *named = instance_head_type(program, module, *arg);

        if (named == nullptr) {
            return nullptr;
        }

        args.push_back(program.types.without_quals(named));
    }

    auto declares = [&module](const SemType *each) {
        return each->kind == SemKind::Tag && (each->tag->sym == nullptr || each->tag->sym->is_c_struct() ||
                                              each->tag->sym->module == &module);
    };
    const SemType *other = args.front();
    std::string head = "'" + trait.name + "<" + describe_type(other) + ">' for '" + describe_type(self) + "'";

    if (!is_struct(self) && !is_struct(other)) {
        error(impl.loc, head + " needs a struct among its two types: C defines the operators of the others (spec 8.8)");
    } else if (!declares(self) && !declares(other)) {
        error(impl.loc, "impl of trait " + head +
                            " must be in the module that declares one of the two types (spec 3.5)");
    } else if (std::ranges::all_of(args, [self](const SemType *arg) { return same_type(arg, self); })) {
        error(impl.loc, head + " is written '" + trait.name + "', without type arguments (spec 8.8)");
    } else {
        return other;
    }

    return nullptr;
}

/**
 * Whether `[[commutative]]` marks the function of `info`, reported where the word means nothing: only the `+` and `*`
 * of two different types have another order to serve (spec 8.8).
 */
bool is_commutative(Program &program, const ImplInfo &info, const OperatorTrait *operators) {
    bool marked = false;

    for (const DeclGroup *item : info.decl->items) {
        if (const Attribute *attr = find_attribute(item->attrs, "commutative"); attr != nullptr) {
            marked = info.other != nullptr && operators->may_commute() &&
                     !same_type(info.other, owner_type(program.types, *info.type));

            if (!marked) {
                error(attr->loc, COMMUTATIVE_PLACE_ERROR);
            }
        }
    }

    return marked;
}

/** Register one impl block (spec 3.2, 3.3, 3.5). */
void collect_impl(Program &program, Module &module, ImplDecl &impl) {
    ImplTable &table = program.impls;
    Symbol *type = resolve_impl_struct(program, module, impl);

    if (impl.is_trait_impl()) {
        bind_trait_path(program, module, impl.trait);
    }

    Symbol *trait = impl.trait.to.sym();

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

    impl.type_sym = type;
    const OperatorTrait *operators = trait != nullptr ? find_operator_trait(*trait) : nullptr;

    if (trait != nullptr && is_float_trait(*trait)) {
        error(impl.loc, "'" + type->name + "' takes no impl of 'Float' from std::ops: only 'float' and 'double' "
                        "satisfy it (spec 8.8)");

        return;
    }

    bool two_types = operators != nullptr && !impl.trait.type_args.empty();

    // C defines the operators of arithmetic and pointer types (spec 3.8, 8.8).
    if (operators != nullptr && !two_types && type->type != nullptr && type->type->kind != SemKind::Tag) {
        error(impl.loc, "'" + type->name + "' takes no impl of '" + trait->name + "' from std::ops: C defines its " +
                            "operators (spec 3.8, 8.8)");

        return;
    }

    const SemType *other = two_types ? other_operand(program, module, impl, *type, *trait) : nullptr;

    if (two_types ? other == nullptr : trait != nullptr && !check_orphan_rule(module, impl, *type, *trait)) {
        return;
    }

    ImplInfo head{.decl = &impl, .module = &module, .type = type, .trait = trait, .other = other, .defined = {}};
    head.both_orders = is_commutative(program, head, operators) || (two_types && operators->compares);

    if (trait != nullptr && implements_already(program, head, operators)) {
        return;
    }

    TypeFunctions &functions = table.by_owner[type];
    ImplInfo &info = table.all.emplace_back(std::move(head));

    for (DeclGroup *item : impl.items) {
        if (item->kind == GroupKind::Declarations) {
            add_impl_function(program, module, info, functions, *item->decl);
        }
    }

    if (two_types) {
        functions.operators.push_back(&info);

        // Its other type finds it too, if it is a struct of its own.
        if (is_struct(other) && !same_type(other, owner_type(program.types, *type))) {
            table.by_owner[type_owner(program, other, impl.loc)].operators_from_right.push_back(&info);
        }

        return;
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
