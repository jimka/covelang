// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <algorithm>
#include <functional>
#include <optional>
#include <ranges>
#include <utility>

#include "sema/check_internal.h"
#include "sema/fixes.h"
#include "sema/lookup.h"
#include "sema/names.h"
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
        auto length = constant_count(type->array_size, type);

        return _types.array_of(lower_type(type->base), length, type->array_size != nullptr);
    }

    if (type->kind == TypeKind::Function) {
        std::vector<const SemType *> params;

        for (Param &param : type->params) {
            params.push_back(param_type(param));
        }

        return _types.function(lower_type(type->base), std::move(params), type->variadic);
    }

    const SemType *lowered = type->rare->lanes.name.empty() ? lower_base(type) : lower_vector(type);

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
    const SemType *made = type->rare->columns.name.empty()
                              ? vector_type(_types, lane, type->rare->lanes.name, problem)
                              : matrix_type(_types, lane, *type, problem);

    if (made == nullptr) {
        error((type->rare->columns.name.empty() ? type->rare->lanes : type->rare->columns).loc, problem);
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
        const SemType *operand = base->rare->typeof_expr != nullptr ? check_typeof(*base)
                                                                    : lower_type(base->rare->typeof_type);

        return _types.with_quals(base->rare->typeof_unqual ? _types.without_quals(operand) : operand, base->quals);
    }

    if (base->kind == TypeKind::AtomicSpecifier) {
        return _types.with_quals(lower_type(base->base), static_cast<uint8_t>(base->quals | QUAL_ATOMIC));
    }

    if (base->kind == TypeKind::Macro) {
        return _types.with_quals(macro_type(base), base->quals);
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
    if (path.to.type_param() != nullptr) {
        return _types.type_param(*path.to.type_param());
    }

    if (path.to.sym() != nullptr) {
        switch (path.to.sym()->kind) {
        case SymbolKind::Typedef:
            return path.to.sym()->decl != nullptr ? decl_type(path.to.sym()->decl) : _types.unknown();
        case SymbolKind::Tag:
            if (path.to.sym()->is_generic()) {
                bool lowered = !path.type_arg_types.empty();
                std::vector<const SemType *> args = type_arguments(path);

                // Bounds are checked once per name; an impl head's at the head, not at `Self` in the impl (spec 8.7).
                if (!lowered && !args.empty() && path.segments[0].name != "Self") {
                    check_bounds(*path.to.sym()->type_params(), args, path.loc(), path.to.sym()->name);
                }

                return args.empty() ? _types.unknown() : _types.tag_type(_types.instance_tag(*path.to.sym(), args));
            }

            // `Self` is the type its impl is on: a built-in or pointer type (spec 3.8), a family's member (spec 8.6).
            return path.rare->self_impl != nullptr ? impl_type(_types, *path.rare->self_impl)
                                                   : owner_type(_types, *path.to.sym());
        case SymbolKind::Trait:
            // `Self` in a trait's declarations, a type parameter of the trait (spec 3.3, 8.7).
            return _types.type_param(path.to.sym()->trait_def->self_param);
        case SymbolKind::Function:
        case SymbolKind::Variable:
        case SymbolKind::EnumConstant:
            return _types.unknown();
        }
    }

    if (path.to.decl() != nullptr) {
        return decl_type(path.to.decl());
    }

    if (path.to.tag() != nullptr) {
        return _types.tag_type(_types.tag_for_definition(*path.to.tag()));
    }

    // A macro whose expansion is not a type, `VEC` or `ALIGNED`, names one Cove cannot see; a builtin is a function,
    // which report_names reports as not a type (spec 2.4).
    const CName *c = path.to.c_name();
    bool typed = c != nullptr && (c->kind != CKind::Macro || c->names_type);

    if (typed) {
        return view_in(spelling_module(path.loc()), c->type);
    }

    return c != nullptr || c_name_answer(_program, *_at.module, path) == CAnswer::Builtin
               ? _types.unknown()
               : c_name_type(path);
}

/**
 * The type arguments written after `path`, lowered (lower_type_args), with the defaults of those left out (spec 8.2);
 * empty unless they fit `path.sym`'s.
 */
std::vector<const SemType *> Checker::type_arguments(NamePath &path) {
    bool usable = lower_type_args(path.type_args, path.type_arg_types.edit()) &&
                  fill_type_defaults(*path.to.sym(), path.type_arg_types.edit(), _types);

    return usable ? path.type_arg_types.get() : std::vector<const SemType *>{};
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
            Enter head(*this, {.module = impl.module});
            lower_trait_list(impl.decl->trait, impl_type(_types, *impl.decl));
        }
    }

    for (const auto &module : _program.modules) {
        Enter own(*this, {.module = module.get()});
        module->ast.each_type_param_list([&](std::span<TypeParam> params) {
            for (TypeParam &param : params) {
                for (NamePath &bound : param.bounds) {
                    lower_trait_list(bound, _types.type_param(param));
                    mark_key_form(bound, params);
                }
            }
        });
    }

    _waiting_bounds = nullptr;
    _impls.answers.clear();  // answers asked while lists were lowered read unlowered ones (impl_arguments)

    for (const std::function<void()> &check : waiting) {
        check();
    }
}

/** Lower `trait`'s arguments once, then check them against its parameters' bounds, `Self` being `self` (spec 3.3). */
void Checker::lower_trait_list(NamePath &trait, const SemType *self) {
    if (trait.to.sym() == nullptr) {
        return;
    }

    const TraitDecl &decl = *trait.to.sym()->trait_def;

    if (!trait.type_args.empty()) {
        lower_type_args(trait.type_args, trait.type_arg_types.edit());
    }

    check_bounds(decl.type_params, trait.type_arg_types, trait.loc(), trait.to.sym()->name,
                 bind_trait_params(decl, self, trait.type_arg_types));
}

/** Mark the parameter of `params` that `bound`, if a `Key` bound, names as its form (TypeParam::key_trait, spec 7.7). */
void Checker::mark_key_form(const NamePath &bound, std::span<TypeParam> params) {
    const SemType *form = bound.to.sym() != nullptr && is_key_trait(*bound.to.sym()) && !bound.type_arg_types.empty()
                              ? bound.type_arg_types.front()
                              : nullptr;
    auto named = form != nullptr && form->kind == SemKind::Param
                     ? std::ranges::find(params, form->param, [](const TypeParam &p) { return &p; })
                     : params.end();

    if (named != params.end()) {
        named->key_trait = bound.to.sym();
    }
}

/** Where the bounds of the module checked record the impls they rest on (Program::bound_impls); null outside one. */
std::unordered_set<const ImplInfo *> *Checker::module_bound_impls() {
    return _at.module != nullptr ? &_program.bound_impls[_at.module] : nullptr;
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
        _waiting_bounds->push_back([=, this, module = _at.module] {
            Enter own(*this, {.module = module});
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
            const Symbol *trait = bound.to.sym();
            _impls.cut_off.clear();

            if (trait == nullptr || satisfies(_impls, _types, args[i], *trait, required, module_bound_impls())) {
                continue;
            }

            std::optional<std::vector<const SemType *>> implemented =
                implemented_arguments(_impls, _types, args[i], *trait);
            bool other = implemented.has_value() && !same_arguments(*implemented, required);
            error(loc, "'" + describe_type(args[i]) + "' does not satisfy the bound '" + trait->name +
                           spelled_args(required) + "' of type parameter '" + params[i].name.name + "' of '" +
                           generic + "'" +
                           (other ? ": it implements '" + trait->name + spelled_args(*implemented) + "'" : "") +
                           (is_float_trait(*trait) ? ": only 'float' and 'double', unqualified, satisfy it" : "") +
                           (_impls.cut_off.empty() ? "" : ": " + _impls.cut_off) + " (spec 8.7)");

            if (_impls.cut_off.empty() && functions_of(_impls, args[i]).implemented(*trait) == nullptr) {
                offer_impl(_program, *_at.module, loc, args[i], *trait, required);
            }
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
        const Decl *declared = bound_function(bound, member.name);

        if (declared != nullptr) {
            traits += (traits.empty() ? "" : ", ") + bound.to.sym()->name;
            bool first = found.outcome == MemberLookup::Outcome::Incomplete;
            found = MemberLookup{.outcome = first ? MemberLookup::Outcome::Bound : MemberLookup::Outcome::Ambiguous,
                                 .bound = &bound, .declared = declared, .bound_type = target};
        }
    }

    if (traits.empty()) {
        error(member.loc, "'" + param.name.name + "' has no method '" + member.name + "': no bound of type parameter '" +
                              param.name.name + "' declares it (spec 8.7)");
        suggest_spelling(*_at.module, member, {}, [&](const std::string &meant) {
            return std::ranges::any_of(param.bounds, [&](const NamePath &bound) {
                const Decl *declared = bound_function(bound, meant);

                return declared != nullptr && declared->has_self;
            });
        });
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
            const SemType *arg = _types.type_argument(lower_type(type));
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

    if (tag != nullptr && (tag->def != nullptr ? tag->sym == nullptr : is_unnamed(*tag) || is_block_tag(*tag))) {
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
        return _types.tag_type(*printed_tag(_types, tag->name.to.sym()));
    }

    if (tag->name.to.sym() != nullptr) {
        return _types.tag_type(_types.tag_for_symbol(*tag->name.to.sym()));
    }

    if (const TagDecl *local = tag->name.to.tag()) {
        const TagDecl *def = local->completed_by != nullptr ? local->completed_by : local;

        return def->name.to.c_name() != nullptr ? def->name.to.c_name()->type  // a macro call's (Module::c_local_tags)
                                                : _types.tag_type(_types.tag_for_definition(*def));
    }

    if (tag->has_body) {
        return _types.tag_type(_types.tag_for_definition(*tag));
    }

    TagInfo *c_tag = tag->name.to.c_tag();

    return _types.tag_type(c_tag != nullptr ? *c_tag : _types.c_tag(tag->kind, tag->name.spelling()));
}

/**
 * The length C gives an array of `element` that `list` completes, where Cove cannot count its items: libclang is asked
 * about the list with each designator, and each item that may be several, as the program writes it. Null where that
 * cannot be written or C rejects it.
 */
std::optional<uint64_t> Checker::asked_length(const SemType *element, const Initializer &list) {
    MacroQuestion question;
    question.subject = "an array's length";
    question.standing = true;
    question.counted = &list;
    question.locals = "    " + std::string(UNTOLD_VALUE) + "\n";
    question.block(type_param_in(element));
    std::string object = "    " + c_declaration(element, "__cove_object__[]", true) + " = ";
    object += written_initializer(list, question) + ";\n";
    add_cove_tags(element, true, question);
    auto aligns = [&](std::string_view word) {
        auto asks = [](const std::string &name) { return name.find("lignof") != std::string::npos; };
        return std::ranges::any_of(names_through(*_at.module, std::string(word)), asks);
    };
    question.exact &= !question.unaligned || std::ranges::none_of(c_identifiers(object), aligns);
    CQuestion asked = question.in_function(CQuestion::Kind::Value, object, question_parameters());
    const SemType *array = question.blocking == nullptr ? _program.c_reader->ask(*_at.module, asked).value : nullptr;

    return array != nullptr ? array->length : std::nullopt;
}

/**
 * `type`, or for an array of no length that `init` completes, the array of the length it gives (C23 6.7.11p23): a
 * string's, also in braces (whole_item), else one past the last element a brace list fills, each item one, as Cove
 * rejects brace elision (spec 5.5), or, where Cove cannot count so, C's (asked_length). A length that is written, but
 * that Cove does not compute, stays untold.
 */
const SemType *Checker::completed_array(const SemType *type, const Initializer *init) {
    if (type->kind != SemKind::Array || type->length.has_value() || type->untold_length || init == nullptr) {
        return type;
    }

    Expr *whole = init->is_list ? whole_item(*init, type) : init->expr;

    if (whole != nullptr && (init->is_list || whole->kind == ExprKind::StringLiteral)) {
        return _types.with_quals(_types.array_of(type->base, check_expr(whole)->length, true), type->quals);
    }

    std::optional<uint64_t> length = init->is_list ? std::optional<uint64_t>(0) : std::nullopt;
    uint64_t next = 0;  // the element the next positional item fills
    bool counted = true;

    for (size_t i = 0; counted && i < init->items.size(); i++) {
        const std::vector<Designator> &designators = init->items[i].designators;
        Expr *index = designators.empty() || designators[0].is_field ? nullptr : designators[0].index;
        check_expr(index);
        std::optional<uint64_t> at = designators.empty() ? std::optional(next) : constant_count(index);
        bool inside = designators.size() > 1 && i + 1 < init->items.size() && init->items[i + 1].designators.empty();
        counted = at.has_value() && !inside && several_items(init->items[i].value->expr, type->base) == false;
        length = counted ? std::optional(std::max(*length, *at + 1)) : asked_length(type->base, *init);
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
    const Module *asking = _at.module;
    Enter own(*this, place_of(*decl->group), decl->group->in_body);
    const SemType *result = _types.unknown();
    Expr *init = decl->init != nullptr ? decl->init->expr : nullptr;
    auto no_type = [&](const Loc &loc, const std::string &why) {
        error(loc, "'" + decl->name.name + "' takes its type from its initializer, which " + why + " (C23 6.7.10)");
    };

    if (innermost(decl->type)->kind == TypeKind::Inferred && decl->init != nullptr && decl->init->is_list) {
        no_type(decl->init->loc, "is a brace list; write the type");
    } else if (decl->type->kind != TypeKind::Inferred) {
        result = lower_type(decl->type);
    } else if (init != nullptr) {
        // C23 `auto`: the declared type is the initializer's, after array and function decay, with the declaration's
        // qualifiers for its own. A `void` value gives none: the declaration is the error, not each use of its name.
        const SemType *value = _types.without_quals(_types.decayed(check_expr(init)));
        const MacroAnswer *macro = strip_parens(init)->rare->macro_answer;
        result = is_void(value) ? _types.unknown() : _types.with_quals(value, decl->type->quals);

        // A macro's call that is a statement was reported (macro_call_type).
        if (is_void(value) && (macro == nullptr || macro->value != nullptr)) {
            no_type(init->loc, "has the type 'void'");
        } else if (is_bit_field(init)) {
            no_type(init->loc, "is a bit-field; write the type");
        }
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

    bool constant = (decl->group->storage & STORAGE_CONSTEXPR) != 0;  // implicitly const (C23 6.7.2)
    Scoped header(_at.in_header, initializer_header(*decl->group));
    result = _decl_types[decl] = _types.with_quals(result, constant ? QUAL_CONST : 0);  // which its initializer reads
    result = _decl_types[decl] = completed_array(result, decl->init);
    _decls_in_progress.erase(decl);

    return view_in(asking, result);
}

const SemType *Checker::view(const SemType *type) {
    return view_in(_at.module, type);
}

const SemType *Checker::view_in(const Module *module, const SemType *type) {
    if (module == nullptr || type == nullptr || !type->c_tag) {
        return type;
    }

    if (auto memo = _views.find({module, type}); memo != _views.end()) {
        return memo->second;
    }

    TagInfo *tag = type->kind == SemKind::Tag ? type->tag : nullptr;
    bool undefined = tag != nullptr && undefined_c_tag(*tag);
    std::string name = undefined ? without_keyword(tag->name()) : "";
    const Symbol *cove = undefined ? printed_c_tag(*module, tag->kind, name) : nullptr;
    TagInfo *definition = cove != nullptr ? printed_tag(_types, cove)
                          : undefined     ? c_tag_in(*module, tag->kind, name)
                                          : nullptr;

    if (cove != nullptr) {
        _program.c_tag_owners[module].insert(cove->module);
    }

    auto view_part = [&](const SemType *part) { return view_in(module, part); };

    return _views[{module, type}] = definition != nullptr
                                        ? _types.with_quals(_types.tag_type(*definition), type->quals)
                                        : _types.with_parts(type, view_part);
}

const Module *Checker::spelling_module(const Loc &loc) const {
    for (const auto &module : _program.modules) {
        if (module->file.get() == loc.file) {
            return module.get();
        }
    }

    return nullptr;  // a place in no module's file; none is, as every declaration and bound name is written in one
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
    const CName *type = c_meaning(*_at.module, "__builtin_va_list").type.name;
    param.sem = _param_types[&param] = _types.decayed(type != nullptr ? type->type : _types.unknown());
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
        Enter own(*this, {.module = spelling_module(tag.def->loc)}, tag.def->in_body);
        tag.fields_state = FieldsState::Building;
        collect_fields(*tag.def, tag.fields);
        tag.fields_state = FieldsState::Built;
    }

    return &tag.fields;
}

/** True for a C11 anonymous struct or union member: no declarators and an unnamed tag definition. */
bool is_anonymous_member(const DeclGroup &group) {
    const Type *base = group.base;

    return group.decl == nullptr && base != nullptr && base->kind == TypeKind::Tag && base->tag->has_body &&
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
 * marked with its tag (Field::anonymous), and `const` where the member it came through is, which clang does not say.
 */
void Checker::collect_fields(const TagDecl &def, std::vector<Field> &out) {
    for (const DeclGroup *group : def.members) {
        Decl *decl = group->decl;

        if (decl != nullptr) {
            decl->sem = lower_type(decl->type);
        }

        if (decl != nullptr && !decl->name.name.empty()) {
            out.push_back(Field{decl->name.name, decl->sem, group->is_compose, decl->name.loc});
            out.back().bit_field = decl->bit_width != nullptr;
        }

        if (is_anonymous_member(*group)) {
            TagInfo &inner = _types.tag_for_definition(*group->base->tag);

            for (Field field : *fields_of(inner)) {
                field.anonymous = &inner;
                // A composed struct promotes only unqualified (composable_struct).
                uint8_t quals = field.is_composed ? 0 : group->base->quals & QUAL_CONST;
                field.type = _types.with_quals(field.type, quals);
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
    const SemType *type = _types.tag_type(tag);

    // fields_of builds the fields reads_field reads.
    if (fields_of(tag) != nullptr && reads_field(type, name)) {
        return {.outcome = MemberLookup::Outcome::Field, .field = &*std::ranges::find(tag.fields, name, &Field::name)};
    }

    return lookup_impl_member(type, name);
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

    const CName *macro = tag.def == nullptr ? c_meaning(*_at.module, member.name).expands(called) : nullptr;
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
 * tell, with the reason, when C gives it none. It is the macro, at the macro's place, which the use means, so the
 * index records the use as the macro's, by its name, and hover shows the macro's doc statement.
 */
const Field *Checker::macro_member(TagInfo &tag, const Ident &member, const CName &macro) {
    std::string record = c_declaration(_types.pointer_to(_types.tag_type(tag)), "");
    std::string probe = result_probe("(((" + record + ")0)->" + member.name + ")");
    const MacroAnswer &answer =
        _program.c_reader->ask(*_at.module, probe_question(CQuestion::Kind::Value, probe));
    const SemType *type = answer.value != nullptr
                              ? view(answer.value)
                              : _types.untold("libclang reports \"" + answer.problem + "\" for the member macro '" +
                                              member.name + "' of '" + tag.name() + "'");

    return _types.keep_field(Field{.name = member.name, .type = type,
                                   .c_place = {macro.file, macro.line, macro.col, macro.doc}, .is_macro = true});
}

/**
 * Spec 3.4 steps 3–4 for the impl functions of kind `kind` of `type`, a struct, built-in or pointer type (spec 3.8),
 * which its TypeFunctions hold: an instance's generic's (spec 8.6) and a C struct's declared-only twin's (C23 6.2.7)
 * among them.
 */
ImplLookup Checker::lookup_type_impls(const SemType *type, const std::string &name, ImplFunctionKind kind) {
    return lookup_impl_function(functions_of(_impls, type), name, *_at.module, kind);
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
