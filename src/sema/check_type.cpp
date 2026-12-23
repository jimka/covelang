// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <algorithm>
#include <functional>
#include <optional>
#include <ranges>
#include <utility>

#include "sema/check_internal.h"
#include "sema/lookup.h"
#include "support/diag.h"

namespace cove {

/** Lower a syntactic type to a semantic type: derived layers around a lowered base. */
const SemType *Checker::lower_type(Type *type) {
    if (type == nullptr) {
        return _types.unknown();
    }

    if (type->kind == TypeKind::Pointer) {
        return _types.with_quals(_types.pointer_to(lower_type(type->base)), type->quals);
    }

    if (type->kind == TypeKind::Array) {
        return _types.array_of(lower_type(type->base), constant_count(type->array_size), type->array_size != nullptr);
    }

    if (type->kind == TypeKind::Function) {
        std::vector<const SemType *> params;

        for (Param &param : type->params) {
            params.push_back(param_type(param));
        }

        return _types.function(lower_type(type->base), std::move(params), type->variadic);
    }

    const SemType *lowered = type->lanes.name.empty() ? lower_base(type) : lower_vector(type);

    // Where `atomic` is written, not again at each use of a typedef that has it (spec 7.17).
    if (lowered->kind == SemKind::Matrix &&
        ((type->quals & QUAL_ATOMIC) != 0 || type->kind == TypeKind::AtomicSpecifier)) {
        error(type->loc, "a matrix cannot be 'atomic': C would load and store it through libatomic, which takes a "
                         "hidden lock for any matrix over 16 bytes; guard it with a mutex instead (spec 7.17)");

        return _types.unknown();
    }

    return lowered;
}

/**
 * Lower `float<4>`, a vector of the base `type` names (spec 7.11), or `float<3,4>`, a matrix of such column vectors
 * (7.17); unknown after reporting why it cannot be one, at its first count.
 */
const SemType *Checker::lower_vector(Type *type) {
    std::string problem;
    const SemType *lane = lower_base(type);
    const SemType *made = type->columns.name.empty()
                              ? vector_type(_types, lane, type->lanes.name, problem)
                              : matrix_type(_types, lane, *type, problem);

    if (made == nullptr) {
        error((type->columns.name.empty() ? type->lanes : type->columns).loc, problem);
    }

    return made != nullptr ? made : _types.unknown();
}

/** Lower a base type (builtin, typedef name, tag, `typeof`, `atomic(T)`), applying its qualifiers. */
const SemType *Checker::lower_base(Type *base) {
    if (base->kind == TypeKind::Builtin && base->bitint_width != nullptr) {
        return _types.with_quals(lower_bit_int(*base), base->quals);
    }

    if (base->kind == TypeKind::Builtin) {
        return _types.with_quals(_types.builtin(base->builtin), base->quals);
    }

    if (base->kind == TypeKind::Named) {
        return _types.with_quals(lower_named(base->name), base->quals);
    }

    if (base->kind == TypeKind::Tag) {
        return _types.with_quals(lower_tag(base->tag), base->quals);
    }

    if (base->kind == TypeKind::Typeof) {
        const SemType *operand = base->typeof_expr != nullptr ? check_typeof(base->typeof_expr)
                                                              : lower_type(base->typeof_type);

        return _types.with_quals(base->typeof_unqual ? _types.without_quals(operand) : operand, base->quals);
    }

    if (base->kind == TypeKind::AtomicSpecifier) {
        return _types.with_quals(lower_type(base->base), static_cast<uint8_t>(base->quals | QUAL_ATOMIC));
    }

    if (base->kind == TypeKind::Macro) {
        return _types.with_quals(base->macro_answer->type, base->quals);
    }

    if (base->kind == TypeKind::Results) {
        std::vector<const SemType *> elements;

        for (Type *element : base->results) {
            elements.push_back(lower_type(element));
        }

        return _types.results(std::move(elements));
    }

    return _types.unknown();
}

/**
 * Lower `bitint(N)` or `unsigned bitint(N)`, whose width is a decimal literal, as a vector's lane count is (spec 7.1,
 * 7.11); unknown after reporting another width.
 */
const SemType *Checker::lower_bit_int(const Type &base) {
    const Expr *width = base.bitint_width;
    bool is_unsigned = base.builtin == BuiltinKind::UnsignedBitInt;
    long long bits = width->kind == ExprKind::IntLiteral ? decimal_count(width->text) : -1;

    // C23 6.2.5: a signed bit-precise type needs a sign bit and a value bit, an unsigned one a value bit.
    if (bits < 0) {
        error(width->loc, "the width of 'bitint' must be a decimal literal, as in 'bitint(24)' (spec 7.1)");
    } else if (bits < (is_unsigned ? 1 : 2)) {
        error(width->loc, is_unsigned ? "an unsigned 'bitint' needs at least 1 bit (spec 7.1)"
                                      : "a signed 'bitint' needs at least 2 bits (spec 7.1)");
    }

    return bits >= (is_unsigned ? 1 : 2) ? _types.bit_int(is_unsigned, static_cast<uint32_t>(bits)) : _types.unknown();
}

/** Lower a typedef or tag used as a type name; unknown if it names nothing the frontend can see, Cove or C header. */
const SemType *Checker::lower_named(NamePath &path) {
    if (path.local.type_param != nullptr) {
        return _types.type_param(*path.local.type_param);
    }

    if (path.sym != nullptr) {
        switch (path.sym->kind) {
        case SymbolKind::Typedef:
            return path.sym->decl != nullptr ? decl_type(path.sym->decl) : _types.unknown();
        case SymbolKind::Tag:
            if (path.sym->is_generic()) {
                bool lowered = !path.type_arg_types.empty();
                std::vector<const SemType *> args = type_arguments(path);

                // Bounds are checked once per name; an impl head's at the head, not at `Self` in the impl (spec 8.7).
                if (!lowered && !args.empty() && path.segments[0].name != "Self") {
                    check_bounds(*path.sym->type_params(), args, path.loc(), path.sym->name);
                }

                return args.empty() ? _types.unknown() : _types.tag_type(_types.instance_tag(*path.sym, args));
            }

            // `Self` is the type its impl is on: a built-in or pointer type (spec 3.8), a family's member (spec 8.6).
            return path.self_impl != nullptr ? impl_type(_types, *path.self_impl) : owner_type(_types, *path.sym);
        case SymbolKind::Trait:
            // `Self` in a trait's declarations, a type parameter of the trait (spec 3.3, 8.7).
            return _types.type_param(path.sym->trait_def->self_param);
        case SymbolKind::Function:
        case SymbolKind::Variable:
        case SymbolKind::EnumConstant:
            return _types.unknown();
        }
    }

    if (path.local.decl != nullptr) {
        return decl_type(path.local.decl);
    }

    if (path.local.tag != nullptr) {
        return _types.tag_type(_types.tag_for_definition(*path.local.tag));
    }

    // A macro whose expansion is not a type, `VEC` or `ALIGNED`, names one Cove cannot see; a builtin is a function,
    // which report_names reports as not a type (spec 2.4).
    bool typed = path.c_decl != nullptr && (path.c_decl->kind != CKind::Macro || path.c_decl->names_type);

    return typed ? view_in(spelling_module(path), path.c_decl->type)
                 : path.c_decl != nullptr || c_answer(path) == CAnswer::Builtin ? _types.unknown()
                                                                               : c_name_type(path);
}

/**
 * The type arguments written after `path`, lowered (lower_type_args), with the defaults of those left out (spec 8.2);
 * empty unless they fit `path.sym`'s.
 */
std::vector<const SemType *> Checker::type_arguments(NamePath &path) {
    bool usable = lower_type_args(path.type_args, path.type_arg_types) &&
                  fill_type_defaults(*path.sym, path.type_arg_types, _types);

    return usable ? path.type_arg_types : std::vector<const SemType *>{};
}

/**
 * Lower every list of trait arguments, each impl head's and each bound's, in the module that writes it, before any
 * bound is checked (spec 3.3, 8.7): lowering a type checks the bounds of each instance it names, which read other
 * lists, so those checks wait until every list is lowered.
 */
void Checker::lower_trait_arguments() {
    std::vector<std::function<void()>> waiting;
    _waiting_bounds = &waiting;

    for (const ImplInfo &impl : _impls.all) {
        if (impl.trait != nullptr) {
            _module = impl.module;
            lower_trait_list(impl.decl->trait, impl_type(_types, *impl.decl));
        }
    }

    for (const auto &module : _program.modules) {
        _module = module.get();
        module->ast.each_type_param_list([&](std::vector<TypeParam> &params) {
            for (TypeParam &param : params) {
                for (NamePath &bound : param.bounds) {
                    lower_trait_list(bound, _types.type_param(param));
                }
            }
        });
    }

    _waiting_bounds = nullptr;

    for (const std::function<void()> &check : waiting) {
        check();
    }

    _module = nullptr;
}

/** Lower `trait`'s arguments once, then check them against its parameters' bounds, `Self` being `self` (spec 3.3). */
void Checker::lower_trait_list(NamePath &trait, const SemType *self) {
    if (trait.sym == nullptr) {
        return;
    }

    const TraitDecl &decl = *trait.sym->trait_def;
    lower_type_args(trait.type_args, trait.type_arg_types);
    check_bounds(decl.type_params, trait.type_arg_types, trait.loc(), trait.sym->name,
                 bind_trait_params(decl, self, trait.type_arg_types));
}

/**
 * The type arguments with which `type` implements `trait` (spec 3.3, 8.7): a type parameter's are those of its one
 * bound naming the trait, any other type's those of the impl that applies to it; none if it does not implement it.
 */
std::optional<std::vector<const SemType *>> Checker::implemented_arguments(const SemType *type, const Symbol &trait) {
    const SemType *unqualified = _types.without_quals(type);

    if (unqualified->kind == SemKind::Param) {
        const std::vector<NamePath> &bounds = unqualified->param->bounds;
        auto bound = std::ranges::find(bounds, &trait, &NamePath::sym);

        return bound != bounds.end() ? std::optional(bound->type_arg_types) : std::nullopt;
    }

    const TraitFunctions *entry = functions_of(_impls, unqualified).implemented(trait);

    return entry != nullptr ? std::optional(entry->arguments(_types, unqualified)) : std::nullopt;
}

/** True if two lists of type arguments are the same: each pair the same type, or either unknown, an earlier error's. */
bool Checker::same_arguments(const std::vector<const SemType *> &a, const std::vector<const SemType *> &b) {
    return std::ranges::equal(a, b, [](const SemType *x, const SemType *y) {
        return x == y || is_unknown(x) || is_unknown(y);
    });
}

/**
 * True if `type` satisfies the bound `trait` with the arguments `args` (spec 8.7): a std::ops trait with no impl, as
 * satisfies_intrinsically says, which alone decides `Float`; else when it implements `trait` with `args`, a type
 * parameter by its bound, any other type by the impl that applies to it, a generic trait impl only when the instance's
 * arguments satisfy its bounds.
 */
bool Checker::satisfies(const SemType *type, const Symbol &trait, const std::vector<const SemType *> &args) {
    const SemType *unqualified = _types.without_quals(type);

    // std::ops' traits take no arguments; `Float` wants the type unqualified.
    if (satisfies_intrinsically(is_float_trait(trait) ? type : unqualified, trait)) {
        return true;
    }

    if (is_float_trait(trait)) {
        return false;
    }

    std::optional<std::vector<const SemType *>> implemented = implemented_arguments(unqualified, trait);

    if (!implemented.has_value() || !same_arguments(*implemented, args)) {
        return false;
    }

    if (unqualified->kind == SemKind::Param) {
        return true;
    }

    const TraitFunctions *entry = functions_of(_impls, unqualified).implemented(trait);

    // A merged entry's functions may come from the generic's or family's impl, whose module the bound then uses.
    if (_module != nullptr) {
        _program.bound_impls[_module].insert(entry->impl);

        for (const Symbol *function : entry->functions | std::views::values) {
            _program.bound_impls[_module].insert(function->impl);
        }
    }

    return impl_applies(*entry->impl, unqualified);
}

/** A generic impl's arguments for `type` must satisfy its parameters' bounds (spec 8.6, 8.7). */
bool Checker::impl_applies(const ImplInfo &impl, const SemType *type) {
    const std::vector<TypeParam> &params = impl.decl->type_params;
    Substitution binding = bind_type_params(params, impl_arguments(impl, type));

    for (const TypeParam &param : params) {
        const SemType *arg = _types.substitute(_types.type_param(param), binding);

        for (const NamePath &bound : param.bounds) {
            std::vector<const SemType *> required = _types.substitute_all(bound.type_arg_types, binding);

            if (bound.sym != nullptr && !satisfies(arg, *bound.sym, required)) {
                return false;
            }
        }
    }

    return true;
}

/**
 * Report each of `args` that does not satisfy a bound of the type parameter of `generic` at its position (B2), each
 * bound's arguments read with `params` bound to `args` on top of `binding`, the parameters they may name besides:
 * a function's impl's, or a trait's `Self` and parameters. While lower_trait_arguments runs, the check waits.
 */
void Checker::check_bounds(std::span<const TypeParam> params, const std::vector<const SemType *> &args,
                           const Loc &loc, const std::string &generic, Substitution binding) {
    if (_waiting_bounds != nullptr) {
        // satisfies records bound_impls for the module that uses the impl.
        _waiting_bounds->push_back([=, this, module = _module] {
            _module = module;
            check_bounds(params, args, loc, generic, binding);
        });

        return;
    }

    for (size_t i = 0; i < params.size() && i < args.size(); i++) {
        binding[&params[i]] = args[i];
    }

    for (size_t i = 0; i < params.size() && i < args.size(); i++) {
        for (const NamePath &bound : params[i].bounds) {
            std::vector<const SemType *> required = _types.substitute_all(bound.type_arg_types, binding);

            if (bound.sym == nullptr || satisfies(args[i], *bound.sym, required)) {
                continue;
            }

            std::optional<std::vector<const SemType *>> implemented = implemented_arguments(args[i], *bound.sym);
            bool other = implemented.has_value() && !same_arguments(*implemented, required);
            error(loc, "'" + describe_type(args[i]) + "' does not satisfy the bound '" + bound.sym->name +
                           spelled_args(required) + "' of type parameter '" + params[i].name.name + "' of '" +
                           generic + "'" +
                           (other ? ": it implements '" + bound.sym->name + spelled_args(*implemented) + "'" : "") +
                           (is_float_trait(*bound.sym) ? ": only 'float' and 'double', unqualified, satisfy it" : "") +
                           " (spec 8.7)");
        }
    }
}

/**
 * Check each default of `params`, the type parameters of `generic`, at its parameter: a usable type argument (spec
 * 8.3) that satisfies the parameter's bounds (spec 8.2, 8.7).
 */
void Checker::check_type_defaults(const std::vector<TypeParam> &params, const std::string &generic) {
    for (const TypeParam &param : params) {
        std::string reason = param.default_sem != nullptr ? unusable_type_argument(param.default_sem, true) : "";

        if (!reason.empty()) {
            error(param.name.loc, "'" + describe_type(param.default_sem) + "' cannot be a type argument: " + reason +
                                      " (spec 8.3)");
        } else if (param.default_sem != nullptr) {
            check_bounds({&param, 1}, {param.default_sem}, param.name.loc, generic);
        }
    }
}

/** check_bounds for a generic function's `args`, its impl's type arguments first, then its own (spec 8.6, 8.7). */
void Checker::check_function_bounds(const Symbol &function, const std::vector<const SemType *> &args, const Loc &loc) {
    const std::vector<TypeParam> *head = function.impl_type_params();
    std::string name = function.impl != nullptr ? impl_function_spelling(function) : function.name;
    auto own = args.begin() + static_cast<std::ptrdiff_t>(head != nullptr ? head->size() : 0);

    Substitution binding = bind_function_type_args(function, args);

    if (head != nullptr) {
        check_bounds(*head, args, loc, name, binding);
    }

    check_bounds(function.decl->type_params, {own, args.end()}, loc, name, binding);
    note_copy_use(CopyUse{&function, nullptr, {}, nullptr, args, loc});
}

/**
 * Look `member` up in the bounds of the type parameter `target` (spec 8.7): exactly one bound must declare it, else
 * B3 or B5 is reported and the lookup is Incomplete.
 */
MemberLookup Checker::bound_member(const Ident &member, const SemType *target) {
    const TypeParam &param = *target->param;
    MemberLookup found{.outcome = MemberLookup::Outcome::Incomplete};
    std::string traits;

    for (const NamePath &bound : param.bounds) {
        const Decl *declared = bound.sym != nullptr ? find_trait_function(*bound.sym->trait_def, member.name) : nullptr;

        if (declared != nullptr) {
            traits += (traits.empty() ? "" : ", ") + bound.sym->name;
            bool first = found.outcome == MemberLookup::Outcome::Incomplete;
            found = MemberLookup{.outcome = first ? MemberLookup::Outcome::Bound : MemberLookup::Outcome::Ambiguous,
                                 .bound = &bound, .declared = declared, .bound_type = target};
        }
    }

    if (traits.empty()) {
        error(member.loc, "'" + param.name.name + "' has no method '" + member.name + "': no bound of type parameter '" +
                              param.name.name + "' declares it (spec 8.7)");
    } else if (found.outcome == MemberLookup::Outcome::Ambiguous) {
        error(member.loc, "'" + member.name + "' is declared by more than one bound of type parameter '" +
                              param.name.name + "' (" + traits + ") (spec 8.7)");
        found.outcome = MemberLookup::Outcome::Incomplete;
    }

    return found;
}

/**
 * Lower the type arguments `written` into `out` once, reporting each type that cannot be an argument (spec 8.3), which
 * stands as unknown.
 *
 * @returns true if every argument is usable.
 */
bool Checker::lower_type_args(const std::vector<Type *> &written, std::vector<const SemType *> &out) {
    if (out.empty()) {
        for (Type *type : written) {
            const SemType *arg = lower_type(type);
            std::string reason = unusable_type_argument(arg, true);

            if (!reason.empty()) {
                error(type->loc, "'" + describe_type(arg) + "' cannot be a type argument: " + reason + " (spec 8.3)");
                arg = _types.unknown();
            }

            out.push_back(arg);
        }
    }

    return std::ranges::none_of(out, is_unknown);
}

/**
 * Why `type` cannot be a type argument (spec 8.3), or empty if it can or holds the silent unknown, which follows its
 * own error. A copy of a generic declaration spells the argument in every module, so each type must be one that any
 * module can spell and a copy can hold by value.
 *
 * @param top_level - the type is the argument itself, not a part of it: only then are `void`, functions and
 * incomplete structs unusable, since a pointer to them is fine.
 */
std::string Checker::unusable_type_argument(const SemType *type, bool top_level) {
    const TagInfo *tag = type->kind == SemKind::Tag ? type->tag : nullptr;
    bool incomplete = tag != nullptr && tag->kind != TagKind::Enum && tag->def == nullptr &&
                      tag->fields_state != FieldsState::Built;

    if (type->kind == SemKind::Unknown) {
        return type->reason.empty() ? "" : "Cove cannot tell it: " + type->reason;
    }

    if (tag != nullptr && tag->def != nullptr && tag->sym == nullptr) {
        return "it is a struct declared without a tag or at block scope";
    }

    if (type->kind == SemKind::Nullptr) {
        return "it is the type of nullptr";
    }

    if (type->kind == SemKind::Array) {
        return top_level ? "an array type cannot be copied" : "Cove does not keep array sizes in type arguments";
    }

    std::string reason = !top_level                         ? ""
                         : is_void(type)                    ? "it is void"
                         : type->kind == SemKind::Function ? "it is a function type; use a pointer to one"
                         : incomplete                       ? "it is an incomplete struct; use a pointer to it"
                                                            : "";

    for (const SemType *part : type_parts(type)) {
        reason = reason.empty() ? unusable_type_argument(part, false) : reason;
    }

    return reason;
}

/**
 * Lower a `struct`/`union`/`enum` specifier to the one TagInfo of that tag: for a C tag, the one resolution bound,
 * which the C file of the module that spells it means, else, for a tag no C file of it declares, the one Cove shares
 * (spec 2.4).
 */
const SemType *Checker::lower_tag(const TagDecl *tag) {
    // A Cove type written by its C name (printed_c_tag), a typedef's tag included.
    if (tag->name.by_c_name) {
        return _types.tag_type(*tag->name.c_tag);
    }

    if (tag->name.sym != nullptr) {
        return _types.tag_type(_types.tag_for_symbol(*tag->name.sym));
    }

    if (const TagDecl *local = tag->name.local.tag) {
        const TagDecl *def = local->completed_by != nullptr ? local->completed_by : local;

        return _types.tag_type(_types.tag_for_definition(*def));
    }

    if (tag->has_body) {
        return _types.tag_type(_types.tag_for_definition(*tag));
    }

    TagInfo *c_tag = tag->name.c_tag;

    return _types.tag_type(c_tag != nullptr ? *c_tag : _types.c_tag(tag->kind, tag->name.spelling()));
}

/**
 * `type`, or for an array of no length that `init` completes, the array of the length it gives (C23 6.7.11p23): a
 * string's, for an integer element, else one past the last element a brace list fills, each item one, as Cove rejects
 * brace elision (spec 5.5); untold when a designator's index is, or an item continues inside an element.
 */
const SemType *Checker::completed_array(const SemType *type, const Initializer *init) {
    if (type->kind != SemKind::Array || type->length.has_value() || init == nullptr) {
        return type;
    }

    bool braced = init->is_list && init->items.size() == 1 && init->items[0].designators.empty();
    const Initializer *whole = braced && is_integer(type->base) ? init->items[0].value : init;

    if (!whole->is_list && whole->expr->kind == ExprKind::StringLiteral && is_integer(type->base)) {
        return _types.with_quals(_types.array_of(type->base, check_expr(whole->expr)->length, true), type->quals);
    }

    std::optional<uint64_t> length = init->is_list ? std::optional<uint64_t>(0) : std::nullopt;
    uint64_t next = 0;  // the element the next positional item fills

    for (size_t i = 0; length.has_value() && i < init->items.size(); i++) {
        const std::vector<Designator> &designators = init->items[i].designators;
        Expr *index = designators.empty() || designators[0].is_field ? nullptr : designators[0].index;
        check_expr(index);
        std::optional<uint64_t> at = designators.empty() ? std::optional(next) : constant_count(index);
        bool inside = designators.size() > 1 && i + 1 < init->items.size() && init->items[i + 1].designators.empty();
        length = at.has_value() && !inside ? std::optional(std::max(*length, *at + 1)) : std::nullopt;
        next = at.value_or(0) + 1;
    }

    return _types.with_quals(_types.array_of(type->base, length, true), type->quals);
}

/**
 * The type a declaration declares, memoized, as the module being checked reads it (view); C23 `auto` takes its
 * initializer's type, and a typedef's vector attribute makes a vector of its type (spec 7.11), reported once since the
 * result is memoized.
 */

const SemType *Checker::decl_type(const Decl *decl) {
    auto memo = _decl_types.find(decl);

    if (memo != _decl_types.end()) {
        return view(memo->second);
    }

    if (_decls_in_progress.count(decl) > 0) {
        return _types.unknown();
    }

    _decls_in_progress.insert(decl);

    const SemType *result = _types.unknown();

    if (decl->type->kind != TypeKind::Inferred) {
        result = lower_type(decl->type);
    } else if (decl->init != nullptr && !decl->init->is_list) {
        // C23 `auto`: the declared type is the initializer's, after array and function decay and without qualifiers. Its
        // calls are its own constant's, or no constant's, whatever is being checked when it is first typed.
        Symbol *outer = std::exchange(_constant, defined_constant(*decl->group));
        result = _types.without_quals(_types.decayed(check_expr(decl->init->expr)));
        _constant = outer;
    }

    const Attribute *vector = (decl->group->storage & STORAGE_TYPEDEF) != 0 ? vector_attribute(decl->attrs) : nullptr;

    if (vector != nullptr) {
        std::string problem;
        const SemType *type = vector_attribute_type(_types, *vector, result, problem);

        if (type == nullptr) {
            error(vector->loc, problem);
        }

        result = type != nullptr ? type : _types.unknown();
    }

    result = completed_array(result, decl->init);
    _decls_in_progress.erase(decl);
    _decl_types[decl] = result;

    return view(result);
}

const SemType *Checker::view(const SemType *type) {
    return _module != nullptr ? view_in(_module, type) : type;
}

const SemType *Checker::view_in(const Module *module, const SemType *type) {
    if (module == nullptr || type == nullptr) {
        return type;
    }

    if (auto memo = _views.find({module, type}); memo != _views.end()) {
        return memo->second;
    }

    TagInfo *tag = type->kind == SemKind::Tag ? type->tag : nullptr;
    bool undefined = tag != nullptr && undefined_c_tag(*tag);
    std::string name = undefined ? without_keyword(tag->name) : "";
    PrintedTag cove = undefined ? printed_c_tag(*module, _types, tag->kind, name) : PrintedTag{};
    TagInfo *definition = cove.tag != nullptr ? cove.tag : undefined ? c_tag_in(*module, tag->kind, name) : nullptr;

    if (cove.tag != nullptr) {
        _program.c_tag_owners[module].insert(cove.owner->module);
    }

    bool instance = tag != nullptr && !tag->type_args.empty();
    // A list's elements, an instance's arguments, else a function's parameters, then any base.
    std::vector<const SemType *> parts;

    for (const SemType *part : type->kind == SemKind::Results ? type->results : type_parts(type)) {
        parts.push_back(view_in(module, part));
    }

    const SemType *base = type->base != nullptr ? parts.back() : nullptr;
    std::vector<const SemType *> params(parts.begin(), parts.begin() + static_cast<ptrdiff_t>(type->params.size()));
    const SemType *viewed = definition != nullptr            ? _types.tag_type(*definition)
                            : instance                       ? _types.tag_type(_types.instance_tag(*tag->sym, parts))
                            : type->kind == SemKind::Pointer  ? _types.pointer_to(base)
                            : type->kind == SemKind::Array    ? _types.array_of(base, type->length, type->untold_length)
                            : type->kind == SemKind::Function ? _types.function(base, params, type->variadic)
                            : type->kind == SemKind::Results  ? _types.results(parts)
                                                              : _types.without_quals(type);

    return _views[{module, type}] = _types.with_quals(viewed, type->quals);
}

const Module *Checker::spelling_module(const NamePath &path) const {
    for (const auto &module : _program.modules) {
        if (module->file.get() == path.loc().file) {
            return module.get();
        }
    }

    return nullptr;  // a name no module's file spells; none is, as resolution binds only written names
}

/** The type of a parameter after C's adjustment of arrays and functions to pointers. */
const SemType *Checker::param_type(Param &param) {
    auto memo = _param_types.find(&param);

    if (memo != _param_types.end()) {
        return memo->second;
    }

    const SemType *lowered = lower_type(param.type);

    // C's parameter adjustment: arrays and functions are passed as pointers.
    const SemType *adjusted = _types.decayed(lowered);
    _param_types[&param] = adjusted;
    param.sem = adjusted;

    return adjusted;
}

/**
 * Record the type of `param`, a named variadic parameter, the va_list variant's parameter: the target's `va_list`,
 * clang's own `__builtin_va_list`, which the module's C file declares (CLANG_OWN) whatever the module lists or imports,
 * adjusted as a parameter (spec 7.6); unknown where libclang could not read the C file.
 */
void Checker::va_param_type(Param &param) {
    const CDeclarations &clang_own = _module->c_context->names[_module->c_file_lines.size() + CLANG_OWN];
    auto found = clang_own.typedefs.find("__builtin_va_list");
    const SemType *type = found != clang_own.typedefs.end() ? found->second.type : _types.unknown();
    param.sem = _param_types[&param] = _types.decayed(type);
}

/**
 * The named members of a tag: read from its C header, or built from its Cove definition on first use; null when they
 * are unknown or being built.
 */
const std::vector<Field> *Checker::fields_of(TagInfo &tag) {
    if (tag.fields_state == FieldsState::Built) {
        return &tag.fields;
    }

    if (!tag.type_args.empty() && tag.sym != nullptr) {
        fields_of(_types.tag_for_symbol(*tag.sym));

        return _types.instance_fields(tag);
    }

    // A block-scope `struct X;` its block does not complete has no fields, as a Cove tag never defined has none.
    if (tag.def == nullptr || !tag.def->has_body || tag.fields_state == FieldsState::Building) {
        return nullptr;
    }

    if (tag.fields_state == FieldsState::NotBuilt) {
        tag.fields_state = FieldsState::Building;
        collect_fields(*tag.def, tag.fields);
        tag.fields_state = FieldsState::Built;
    }

    return &tag.fields;
}

/** True for a C11 anonymous struct or union member: no declarators and an unnamed tag definition. */
bool is_anonymous_member(const DeclGroup &group) {
    const Type *base = group.base;

    return group.decls.empty() && base != nullptr && base->kind == TypeKind::Tag && base->tag->has_body &&
           !base->tag->has_name();
}

/** `path`'s field names joined with `.`, as in `outer.base`. */
std::string dotted_path(const std::vector<const Field *> &path) {
    std::string text;

    for (const Field *field : path) {
        text += (text.empty() ? "" : ".") + field->name;
    }

    return text;
}

namespace {

/** `path.name` for a member found through composed fields, or `name` alone at depth 0. */
std::string member_path(const std::vector<const Field *> &path, const std::string &name) {
    return path.empty() ? name : dotted_path(path) + "." + name;
}

/** Merge `hit`, found in the struct at `path`, into `result`: the first hit stands, a second one makes it a clash. */
void add_candidate(MemberLookup &result, MemberLookup hit, const std::vector<const Field *> &path,
                   const std::string &name) {
    hit.path = path;

    if (result.outcome == MemberLookup::Outcome::NotFound) {
        result = std::move(hit);

        return;
    }

    if (result.outcome != MemberLookup::Outcome::Clash) {
        result.clashes.push_back(member_path(result.path, name));
        result.outcome = MemberLookup::Outcome::Clash;
    }

    result.clashes.push_back(member_path(path, name));
}

/** True if a field of `path` has `tag` as its composed struct. */
bool path_contains(const std::vector<const Field *> &path, const TagInfo *tag) {
    return std::ranges::any_of(path, [tag](const Field *field) { return composable_struct(field->type) == tag; });
}

} // namespace

/**
 * Append the named members of `def` to `out`, flattening C11 anonymous struct and union members, each field of one
 * marked with its tag (Field::anonymous).
 */
void Checker::collect_fields(const TagDecl &def, std::vector<Field> &out) {
    for (const DeclGroup *group : def.members) {
        if (group->kind != GroupKind::Declarations) {
            continue;
        }

        for (const Decl *decl : group->decls) {
            if (!decl->name.name.empty()) {
                out.push_back(Field{decl->name.name, lower_type(decl->type), group->is_compose, decl->name.loc});
            }
        }

        if (is_anonymous_member(*group)) {
            TagInfo &inner = _types.tag_for_definition(*group->base->tag);

            for (Field field : *fields_of(inner)) {
                field.anonymous = &inner;
                out.push_back(std::move(field));
            }
        }
    }
}

/**
 * Look up member `name` in `tag` (spec 3.4, 5.2), `called` when the member is called: the struct's own fields and
 * methods, then the structs it composes, one depth at a time. A static function counts only when no depth provides the
 * name (spec 5.3).
 */
MemberLookup Checker::lookup_member(TagInfo &tag, const Ident &member, bool called) {
    const std::string &name = member.name;
    std::vector<ComposedStruct> level{ComposedStruct{.path = {}, .tag = &tag}};
    const Symbol *hidden = nullptr;

    while (!level.empty()) {
        MemberLookup found = lookup_at_depth(level, name);

        if (found.outcome != MemberLookup::Outcome::NotFound) {
            return found;
        }

        hidden = hidden != nullptr ? hidden : found.function;
        level = next_depth(level, tag);
    }

    return lookup_unpromoted(tag, member, called, hidden);
}

/** Look up `name` in `tag` alone, without composed structs and without static functions (spec 3.4 steps 2–4). */
MemberLookup Checker::lookup_own_member(TagInfo &tag, const std::string &name) {
    const std::vector<Field> *fields = fields_of(tag);

    if (fields != nullptr) {
        for (const Field &field : *fields) {
            if (field.name == name) {
                return MemberLookup{.outcome = MemberLookup::Outcome::Field, .field = &field};
            }
        }
    }

    return lookup_impl_member(_types.tag_type(tag), name);
}

/** Look up `name` in every struct of one composition depth; two or more hits are a clash (spec 5.2). */
MemberLookup Checker::lookup_at_depth(const std::vector<ComposedStruct> &level, const std::string &name) {
    MemberLookup result;

    for (const ComposedStruct &entry : level) {
        MemberLookup hit = lookup_own_member(*entry.tag, name);

        if (hit.outcome == MemberLookup::Outcome::NotFound) {
            result.function = result.function != nullptr ? result.function : hit.function;
        } else {
            add_candidate(result, std::move(hit), entry.path, name);
        }
    }

    return result;
}

/**
 * The structs one depth below `level`: each composed field of each struct, in field order. A struct already on the
 * entry's path, or the root, is skipped so a by-value cycle cannot loop the search.
 */
std::vector<ComposedStruct> Checker::next_depth(const std::vector<ComposedStruct> &level, const TagInfo &root) {
    std::vector<ComposedStruct> next;

    for (const ComposedStruct &entry : level) {
        const std::vector<Field> *fields = fields_of(*entry.tag);

        if (fields == nullptr) {
            continue;
        }

        for (const Field &field : *fields) {
            TagInfo *composed = field.is_composed ? composable_struct(field.type) : nullptr;

            if (composed != nullptr && composed != &root && !path_contains(entry.path, composed)) {
                std::vector<const Field *> path = entry.path;
                path.push_back(&field);
                next.push_back(ComposedStruct{.path = std::move(path), .tag = composed});
            }
        }
    }

    return next;
}

/**
 * The fallback once no depth provides `member`: a static function of the struct itself, so the caller can say it must
 * be called as `T::m()` (spec 5.3). Otherwise Incomplete or NotFound, carrying `hidden` for the scope hint (spec 3.5).
 * A C struct's member that an object-like macro of the module's C file replaces at the use is the field C gives it
 * there (macro_member); one a function-like macro replaces where it is `called` is Incomplete, as the macro is C, and
 * check_written_member reports it (spec 2.4).
 */
MemberLookup Checker::lookup_unpromoted(TagInfo &tag, const Ident &member, bool called, const Symbol *hidden) {
    const std::string &name = member.name;

    ImplLookup statics = lookup_type_impls(_types.tag_type(tag), name, ImplFunctionKind::Static);

    if (const Symbol *function = statics.any()) {
        return MemberLookup{.outcome = MemberLookup::Outcome::Method, .function = function,
                            .owner = _types.tag_type(tag)};
    }

    hidden = hidden != nullptr ? hidden : statics.out_of_scope;

    const CName *macro = tag.def == nullptr ? replacing_macro(_program, *_module, member, called)
                                            : nullptr;
    const Field *field = macro != nullptr && !macro->function_like ? macro_member(tag, member, *macro) : nullptr;

    if (field != nullptr) {
        return MemberLookup{.outcome = MemberLookup::Outcome::Field, .field = field};
    }

    if (fields_of(tag) == nullptr || macro != nullptr) {
        return MemberLookup{.outcome = MemberLookup::Outcome::Incomplete};
    }

    return MemberLookup{.outcome = MemberLookup::Outcome::NotFound, .function = hidden};
}

/**
 * The member `member` of the C struct or union `tag` that the macro `macro` replaces, as C types it at the use (spec
 * 2.4): `__typeof__((((struct stat *)0)->st_mtime))`, kept by the type table (keep_field), of a type Cove cannot
 * tell, with the reason, when C gives it none; null when libclang cannot be asked. It is the macro, at the macro's
 * place, which the use means, so the index records the use as the macro's, by its name, and hover shows the macro's
 * doc statement.
 */
const Field *Checker::macro_member(TagInfo &tag, const Ident &member, const CName &macro) {
    std::string record = c_declaration(_types.pointer_to(_types.tag_type(tag)), "");
    std::string snippet = "void __cove_value__(void) {\n    __typeof__((((" + record + ")0)->" + member.name +
                          ")) *__cove_result__;\n}\n";
    const MacroAnswer *answer =
        _program.c_reader != nullptr ? &_program.c_reader->ask(*_module, snippet, {}) : nullptr;

    if (answer == nullptr) {
        return nullptr;
    }

    const SemType *type = answer->value != nullptr
                              ? view(answer->value)
                              : _types.untold("libclang reports \"" + answer->problem + "\" for the member macro '" +
                                              member.name + "' of '" + tag.name + "'");

    return _types.keep_field(Field{.name = member.name, .type = type,
                                   .c_place = {macro.file, macro.line, macro.col, macro.doc}, .is_macro = true});
}

/**
 * Spec 3.4 steps 3–4 for the impl functions of kind `kind` of `type`, a struct, built-in or pointer type (spec 3.8),
 * which its TypeFunctions hold: an instance's generic's (spec 8.6) and a C struct's declared-only twin's (C23 6.2.7)
 * among them.
 */
ImplLookup Checker::lookup_type_impls(const SemType *type, const std::string &name, ImplFunctionKind kind) {
    return lookup_impl_function(functions_of(_impls, type), name, *_module, kind);
}

/** Spec 3.4 steps 3–4 for `x.m`: the method `m`, inherent first, then exactly one trait impl. */
MemberLookup Checker::lookup_impl_member(const SemType *type, const std::string &name) {
    ImplLookup methods = lookup_type_impls(type, name, ImplFunctionKind::Method);

    if (methods.outcome == ImplLookup::Outcome::Found) {
        return MemberLookup{.outcome = MemberLookup::Outcome::Method, .function = methods.function, .owner = type};
    }

    if (methods.outcome == ImplLookup::Outcome::Ambiguous) {
        return MemberLookup{.outcome = MemberLookup::Outcome::Ambiguous,
                            .candidates = {methods.candidates.begin(), methods.candidates.end()}};
    }

    return MemberLookup{.outcome = MemberLookup::Outcome::NotFound, .function = methods.out_of_scope};
}

} // namespace cove
