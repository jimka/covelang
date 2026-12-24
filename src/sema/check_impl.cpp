// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <algorithm>
#include <vector>

#include "sema/check_internal.h"
#include "sema/fixes.h"
#include "sema/lookup.h"
#include "support/diag.h"

// The type checker's part of impl blocks and traits (spec 3): trait conformance and method/field clashes, checked
// before function bodies, and calls of impl functions through `x.m()` and `Tr::m(p)`, recorded on the call for the
// emitter (Expr::method, Expr::receiver).

namespace cove {

bool names_variable(const Expr *expr) {
    const NamePath &name = expr->name;

    if (expr->kind != ExprKind::Name) {
        return false;
    }

    if (name.local.decl != nullptr) {
        return (name.local.decl->group->storage & STORAGE_TYPEDEF) == 0;
    }

    const CName *c = name.sym == nullptr ? name.c_decl : nullptr;

    return name.local.param != nullptr || (name.sym != nullptr && name.sym->kind == SymbolKind::Variable) ||
           (c != nullptr && c->kind == CKind::Variable);
}

namespace {

/** The end of a writable method's name whose read-only twin has the name without it (docs/std/README.md). */
constexpr std::string_view MUT_SUFFIX = "_mut";

} // namespace

/**
 * C's lvalue rules for the expression kinds the AST has; a non-lvalue receiver is copied (spec 3.4 step 6). A vector's
 * lane has no address, as clang has it, and a swizzle of several lanes is a new vector, so both are copied (7.11). A C
 * variable is an lvalue, and a macro or a macro call is one when C takes the address of its expansion, as libclang
 * answers (CName::addressable, Expr::addressable).
 */
bool is_lvalue(const Expr *expr) {
    const Expr *lane = strip_parens(expr);

    if (lane->swizzle || (lane->kind == ExprKind::Index && lane->lhs->sem->kind == SemKind::Vector)) {
        return false;
    }

    if (expr->kind == ExprKind::Name) {
        const CName *c = expr->name.sym == nullptr ? expr->name.c_decl : nullptr;

        bool addressable = expr->name.expansion_locals.empty() ? c != nullptr && c->addressable : expr->addressable;

        return names_variable(expr) || (c != nullptr && c->kind == CKind::Macro && addressable);
    }

    if (expr->kind == ExprKind::Call && expr->addressable) {
        return true;
    }

    if (expr->kind == ExprKind::Paren) {
        return is_lvalue(expr->lhs);
    }

    if (expr->kind == ExprKind::Unary) {
        return expr->op == "*";
    }

    if (expr->kind == ExprKind::Member) {
        return expr->op == "->" || expr->auto_derefs > 0 || is_lvalue(expr->lhs);
    }

    return expr->kind == ExprKind::Index || expr->kind == ExprKind::CompoundLiteral ||
           expr->kind == ExprKind::StringLiteral;
}

const SemType *operator_struct(const SemType *left, const SemType *right) {
    auto is_struct = [](const SemType *type) {
        return type != nullptr && type->kind == SemKind::Tag && type->tag->kind == TagKind::Struct;
    };

    return is_struct(left) ? left : is_struct(right) ? right : nullptr;
}

namespace {

/**
 * The qualifiers of the object `expr` designates, with those of each object it is a member, element or column of,
 * which C gives the member or element too (C23 6.5.3.4, 6.7.4); the object a pointer points to is its pointee.
 */
uint8_t object_quals(const Expr *expr) {
    expr = strip_parens(expr);
    bool through_array = expr->kind == ExprKind::Index || (expr->kind == ExprKind::Unary && expr->op == "*");
    SemKind whole = through_array ? expr->lhs->sem->kind : SemKind::Unknown;  // a matrix's column is part of it (7.17)
    const Expr *array = whole == SemKind::Array || whole == SemKind::Matrix ? expr->lhs
                        : expr->kind == ExprKind::Index && expr->rhs->sem->kind == SemKind::Array ? expr->rhs
                                                                                                  : nullptr;

    if (array != nullptr) {
        return expr->sem->quals | object_quals(array);
    }

    if (expr->kind != ExprKind::Member) {
        // A variable's type leaves out the `const` of `constexpr` and of `const auto`.
        const Decl *decl = expr->name.sym != nullptr ? expr->name.sym->decl : expr->name.local.decl;
        bool constant = decl != nullptr && (decl->group->storage & STORAGE_CONSTEXPR) != 0;

        return expr->sem->quals | (constant ? QUAL_CONST : decl != nullptr ? decl->type->quals : 0);
    }

    if (expr->op == "." && expr->auto_derefs == 0) {
        return expr->sem->quals | object_quals(expr->lhs);
    }

    const SemType *object = expr->lhs->sem;

    for (int i = 0; i < std::max(expr->auto_derefs, 1) && object->base != nullptr; i++) {
        object = object->base;
    }

    return expr->sem->quals | object->quals;
}

/** How `x` in `x.m()` is passed as `self` (spec 3.4 step 6, 4.1 rule 4). */
ReceiverKind receiver_kind(const Expr *member) {
    if (member->auto_derefs > 0) {
        return ReceiverKind::Pointer;
    }

    return is_lvalue(member->lhs) ? ReceiverKind::Address : ReceiverKind::Temporary;
}

/**
 * The qualifiers of the object `x.m()` passes to `self` (spec 3.4 step 6): none for a copy of a receiver that is not an
 * lvalue, else those object_quals finds for the member, whose own function type has none, so the receiver's count.
 */
uint8_t receiver_quals(const Expr *member) {
    return receiver_kind(member) == ReceiverKind::Temporary ? 0 : object_quals(member);
}

} // namespace

/** Check every impl block before any function body, so conformance errors come first. */
void Checker::check_impls() {
    for (const ImplInfo &impl : _impls.all) {
        _module = impl.module;
        check_field_clashes(impl);
        const SemType *head = impl_type(_types, *impl.decl);
        const NamePath &target = impl.decl->target;

        // An instance's arguments, or a generic impl's parameters, must satisfy the struct's bounds (spec 8.7).
        // Lowering a type-name head (spec 3.8), or a name path's arguments, checks those of each instance it names, at
        // its name and once, since a name is checked when first lowered and `Self` and `Self::f` share these nodes.
        if (impl.decl->type != nullptr) {
            lower_type(impl.decl->type);
        } else if (head->tag != nullptr && !head->tag->type_args.empty()) {
            check_bounds(*head->tag->sym->type_params(), head->tag->type_args, target.loc(), head->tag->sym->name);
        }

        for (Type *arg : target.type_args) {
            lower_type(arg);
        }

        check_decided_parameters(impl);

        if (impl.trait != nullptr) {
            check_trait_conformance(impl);
            check_replaced_arguments(impl);

            continue;
        }

        // Each function of an impl on one instance or family member that hides a function of its generic's or family's
        // impls must have the hidden one's signature, with the type's arguments in it (spec 8.6): a generic body that
        // calls it was checked against it.
        for (const DeclGroup *item : impl.decl->items) {
            bool is_function = item->kind == GroupKind::Declarations;
            const Symbol *function = is_function ? item->decls.front()->sym : nullptr;
            const Symbol *hidden = function != nullptr ? hidden_function(_impls, *function) : nullptr;
            // A generic impl that does not decide its parameters for the instance does not apply to it (spec 8.6).
            std::optional<std::vector<const SemType *>> args =
                hidden != nullptr ? impl_arguments(_impls, _types, *hidden->impl, head) : std::nullopt;
            Substitution substitution =
                args.has_value() ? bind_type_params(*hidden->impl_type_params(), *args) : Substitution{};

            if (args.has_value() && !same_signature(*hidden->decl, *function->decl, substitution)) {
                error(function->loc, "'" + function->name + "' for '" + impl.type->name + "' must have the signature " +
                                         "of the generic impl's '" + hidden->name + "': '" +
                                         describe_type(_types.substitute(decl_type(hidden->decl), substitution)) +
                                         "' (spec 8.6)");
            } else if (args.has_value() && !std::ranges::equal(hidden->decl->type_params, function->decl->type_params,
                                                               {}, &TypeParam::default_sem, &TypeParam::default_sem)) {
                // Else `x.f<int>()` would take one default in the generic's copies and another outside them.
                error(function->loc, "'" + function->name + "' for '" + impl.type->name + "' must give its type " +
                                         "parameters the defaults of the generic impl's '" + hidden->name + "' (spec " +
                                         "8.6)");
            }
        }
    }

    _module = nullptr;
}

/**
 * Each parameter of `impl` after its struct's must be one that a bound decides from them (spec 8.6): the bound step,
 * run on the impl's own parameters, must leave none open. An impl whose bound names no trait was reported already.
 */
void Checker::check_decided_parameters(const ImplInfo &impl) {
    const std::vector<TypeParam> &params = impl.decl->type_params;
    std::vector<const SemType *> args = decided_arguments(_impls, _types, impl, impl_type(_types, *impl.decl));
    bool unresolved = std::ranges::any_of(params, [](const TypeParam &param) {
        return std::ranges::any_of(param.bounds, [](const NamePath &bound) { return bound.sym == nullptr; });
    });

    for (size_t i = 0; !unresolved && i < args.size(); i++) {
        if (args[i] == nullptr) {
            error(params[i].name.loc, "type parameter '" + params[i].name.name + "' of the impl is not a parameter " +
                                          "of '" + impl.type->name + "', and no bound decides it from them (spec 8.6)");
        }
    }
}

/**
 * Report that `type` does not decide every parameter of `impl` for a use of its function `function` at `loc` (spec
 * 8.6): the one where deciding stopped (undecided_parameter), and why: a cut-off's reason, which decided_arguments leaves in
 * ImplTable::cut_off, else undecided_by_bounds'.
 */
void Checker::report_undecided_parameter(const ImplInfo &impl, const SemType *type, const Loc &loc,
                                         const std::string &function) {
    const std::vector<TypeParam> &params = impl.decl->type_params;
    std::vector<const SemType *> args = decided_arguments(_impls, _types, impl, type);
    size_t open = undecided_parameter(params, args);
    error(loc, "cannot decide type parameter '" + params[open].name.name + "' of the impl of '" + function +
                   "' for '" + describe_type(type) + "': " +
                   (_impls.cut_off.empty() ? undecided_by_bounds(_impls, _types, params, args, open) : _impls.cut_off) +
                   " (spec 8.6)");
}

/**
 * True if `actual` has `expected`'s signature: the same static-ness and number of type parameters of its own, and the
 * same type once `substitution` binds `expected`'s impl parameters and `actual`'s own parameters are read as
 * `expected`'s (spec 8.6).
 */
bool Checker::same_signature(const Decl &expected, const Decl &actual, const Substitution &substitution) {
    if (expected.has_self != actual.has_self || expected.type_params.size() != actual.type_params.size()) {
        return false;
    }

    return matches_trait_type(_types.substitute(decl_type(&expected), substitution),
                              _types.substitute(decl_type(&actual), read_as(expected, actual)));
}

/** `actual`'s own type parameters read as `expected`'s at the same positions (spec 3.3, 8.6). */
Substitution Checker::read_as(const Decl &expected, const Decl &actual) {
    Substitution own;

    for (size_t i = 0; i < actual.type_params.size() && i < expected.type_params.size(); i++) {
        own[&actual.type_params[i]] = _types.type_param(expected.type_params[i]);
    }

    return own;
}

/**
 * An own impl of a trait on an instance or a family's member, whose functions hide the generic impl's (spec 8.6), must
 * give the trait the arguments the generic impl gives the type: generic code was checked against those.
 */
void Checker::check_replaced_arguments(const ImplInfo &impl) {
    const TraitFunctions *replaced = replaced_trait(_impls, impl);
    const SemType *type = impl_type(_types, *impl.decl);
    const std::vector<const SemType *> &given = impl.decl->trait.type_arg_types;
    std::vector<const SemType *> generic =
        replaced != nullptr ? replaced->arguments(_impls, _types, type).value_or(given) : given;

    if (!same_arguments(given, generic)) {
        const std::string &trait = impl.trait->name;
        error(impl.decl->trait.loc(), "'" + describe_type(type) + "' implements '" + trait + spelled_args(given) +
                                          "', but the generic impl whose functions it hides gives '" + trait +
                                          spelled_args(generic) + "' (spec 8.6)");
    }
}

/**
 * A method named like a field could never be called through `.`, since fields come first (reads_field, spec 3.4): one
 * of the struct's, or a swizzle for a method of an inherent impl on a vector type, a family's included (spec 7.11); a
 * trait impl's method named like a swizzle is reached as `Tr::m(p)`.
 */
void Checker::check_field_clashes(const ImplInfo &impl) {
    const SemType *target = impl_type(_types, *impl.decl);
    bool lanes = target->kind == SemKind::Vector;

    if (is_record(target)) {
        fields_of(*target->tag);  // builds the fields reads_field reads
    }

    for (const DeclGroup *item : impl.decl->items) {
        for (const Decl *decl : item->decls) {
            const std::string &name = decl->name.name;

            if (decl->has_self && reads_field(target, name) && !(lanes && impl.trait != nullptr)) {
                error(decl->name.loc, "method '" + name + "' has the same name as " +
                                          (lanes ? "a swizzle, which '." + name + "' on '" + describe_type(target) +
                                                       "' reads before any method (spec 3.4, 7.11)"
                                                 : "a field of '" + describe_type(target) + "' (spec 3.4)"));
            }
        }
    }
}

/**
 * Spec 3.3: the impl defines exactly the trait's functions, each matching its declaration, but those the generic impl
 * whose functions it hides gives the type, when that impl applies to it (spec 8.6).
 */
void Checker::check_trait_conformance(const ImplInfo &impl) {
    const TraitDecl &trait = *impl.trait->trait_def;
    const TraitFunctions *replaced = replaced_trait(_impls, impl);
    const SemType *type = impl_type(_types, *impl.decl);
    std::vector<const Decl *> missing;

    for (const DeclGroup *item : trait.items) {
        for (const Decl *declared : item->decls) {
            const std::string &name = declared->name.name;
            bool given = replaced != nullptr && replaced->find(name) != nullptr;

            if (impl.defined.contains(name)) {
                continue;
            }

            if (given && impl_applies(_impls, _types, *replaced->impl, type, module_bound_impls())) {
                continue;
            }

            std::string why = given ? ", which the generic impl of '" + trait.name.name + "' would give, but its " +
                                          "bounds do not hold for '" + impl.type->name + "' (spec 3.3, 8.6)"
                                    : " (spec 3.3)";
            error(impl.decl->loc, "impl of trait '" + trait.name.name + "' for '" + impl.type->name + "' is missing '" +
                                      name + "'" + why);
            note(declared->name.loc, "'" + name + "' is declared here");
            missing.push_back(declared);
        }
    }

    // Before the errors about the functions the impl defines, so that the fix follows the last missing one's.
    offer_missing_functions(_program, impl, missing);

    for (const DeclGroup *item : impl.decl->items) {
        for (const Decl *defined : item->decls) {
            if (const Decl *declared = find_trait_function(trait, defined->name.name)) {
                check_trait_function(impl, *declared, *defined);
            } else {
                error(defined->name.loc, "'" + defined->name.name + "' is not a function of trait '" + trait.name.name +
                                             "' (spec 3.3)");
                suggest_spelling(*impl.module, defined->name, {}, [&](const std::string &meant) {
                    return find_trait_function(trait, meant) != nullptr && !impl.defined.contains(meant);
                });
            }
        }
    }
}

/**
 * Compare an impl function with the trait's declaration: static-ness, constness, own type parameters and bounds (spec
 * 8.7), then the type with `Self` as T.
 */
void Checker::check_trait_function(const ImplInfo &impl, const Decl &declared, const Decl &defined) {
    const std::string &name = defined.name.name;
    const std::string &trait = impl.trait->name;

    if (declared.has_self != defined.has_self) {
        std::string trait_kind = declared.has_self ? "a method" : "static";
        std::string impl_kind = declared.has_self ? "static" : "not";
        error(defined.name.loc, "'" + name + "' is " + trait_kind + " in trait '" + trait + "' but " + impl_kind +
                                    " in this impl (spec 3.1)");

        return;
    }

    if (declared.const_self != defined.const_self) {
        std::string state = declared.const_self ? "const in trait '" + trait + "' but not in this impl"
                                                : "not const in trait '" + trait + "' but const in this impl";
        error(defined.name.loc, "'" + name + "' is " + state + " (spec 3.3)");

        return;
    }

    for (size_t i = 0; i < std::max(declared.type->params.size(), defined.type->params.size()); i++) {
        if (exact_parameter(&declared, i) != exact_parameter(&defined, i)) {
            const std::vector<Param> &params = (i < defined.type->params.size() ? defined : declared).type->params;
            const std::string &param = params[i].name.name;
            std::string written = std::to_string(declared.has_self ? i : i + 1);  // `self` is parameter 0
            error(defined.name.loc, "'" + name + "' does not match trait '" + trait + "': its parameter " +
                                        (param.empty() ? written : "'" + param + "'") +
                                        " is [[exact]] in one and not in the other (spec 7.13)");

            return;
        }
    }

    Substitution trait_binding =
        bind_trait_params(*impl.trait->trait_def, impl_type(_types, *impl.decl), impl.decl->trait.type_arg_types);

    if (!same_bounds(declared, defined, trait_binding)) {
        error(defined.name.loc, "'" + name + "' does not match trait '" + trait + "': its type parameters or their " +
                                    "bounds differ (spec 3.3, 8.7)");

        return;
    }

    if (!same_signature(declared, defined, trait_binding)) {
        error(defined.name.loc, "'" + name + "' does not match trait '" + trait + "': the trait declares '" +
                                    describe_type(decl_type(&declared)) + "', this impl defines '" +
                                    describe_type(decl_type(&defined)) + "' (spec 3.3)");
    }
}

/**
 * Report a call of `method`, whose `self` is not const, on a receiver whose object is const (spec 3.1). The method's
 * trait decides its constness, which an impl of the trait must have (spec 3.3), else its inherent impl does. The
 * hint names the const method of that trait or impl whose name is the method's without `_mut`; else, when the trait
 * or impl is in the source root, it says to declare the method const; else, in a library, there is none.
 *
 * @param quals - the qualifiers of the object `self` would point to.
 * @param method - the impl function, or for a bound the trait's declaration.
 * @param impl - the impl defining `method`; null for a bound.
 * @param trait - the trait declaring `method`; null for an inherent impl's.
 * @param loc - where the error is reported: the method's name, or the first argument of `Tr::m(p)`.
 */
void Checker::check_const_receiver(uint8_t quals, const Decl &method, const ImplInfo *impl, const Symbol *trait,
                                   const Loc &loc) {
    if ((quals & QUAL_CONST) == 0 || method.const_self) {
        return;
    }

    const std::string &name = method.name.name;
    std::string plain = name.ends_with(MUT_SUFFIX) ? name.substr(0, name.size() - MUT_SUFFIX.size()) : "";

    const Decl *twin = plain.empty()                     ? nullptr
                       : trait != nullptr                ? find_trait_function(*trait->trait_def, plain)
                       : impl->defined.contains(plain)   ? impl->defined.at(plain)->decl
                                                         : nullptr;

    const Module &owner_module = trait != nullptr ? *trait->module : *impl->module;
    std::string owner = trait != nullptr ? "trait '" + trait->name + "'" : "the same impl";

    std::string hint = twin != nullptr && twin->has_self && twin->const_self
                           ? "; for read-only access, call '" + plain + "', a const method of " + owner
                       : owner_module.in_source_root
                           ? "; if it does not modify 'self', declare it with 'const' after its parameter list"
                           : "";

    error(loc, "method '" + name + "' is not const, so it cannot be called on a const receiver" + hint + " (spec 3.1)");
}

/**
 * True if `defined`, an impl's function, has the type parameters of `declared`, its trait's: as many, with the same set
 * of bounds at each position, each a trait with its arguments, `declared`'s read through `trait`, the trait's `Self`
 * and parameters, and `defined`'s own parameters read as `declared`'s (spec 8.7).
 */
bool Checker::same_bounds(const Decl &declared, const Decl &defined, const Substitution &trait) {
    Substitution own = read_as(declared, defined);

    // A parameter names each trait in one bound (spec 8.7), so as many bounds, each matched, are the same set.
    return std::ranges::equal(declared.type_params, defined.type_params, [&](const TypeParam &a, const TypeParam &b) {
        return a.bounds.size() == b.bounds.size() && std::ranges::all_of(a.bounds, [&](const NamePath &x) {
                   return std::ranges::any_of(b.bounds, [&](const NamePath &y) {
                       return x.sym == y.sym && same_arguments(_types.substitute_all(x.type_arg_types, trait),
                                                               _types.substitute_all(y.type_arg_types, own));
                   });
               });
    });
}

/**
 * The type of `x.m(args)` or `x->m(args)`: a method call, or a call through a field (spec 3.4); a call made with its
 * `method` set calls that function.
 */
const SemType *Checker::member_call_type(Expr *call) {
    Expr *member = call->lhs;
    // A call made bound to its function, a comparison's view (spec 8.8), looks up no name.
    MemberLookup found = call->method == nullptr ? find_member(member, true)
                                                 : MemberLookup{.outcome = MemberLookup::Outcome::Method,
                                                                .function = call->method,
                                                                .owner = _types.without_quals(member->lhs->sem)};

    for (Expr *arg : call->args) {
        check_expr(arg);
    }

    bool method = found.outcome == MemberLookup::Outcome::Method || found.outcome == MemberLookup::Outcome::Bound;

    if (method && member->op == "->") {
        error(member->member.loc, "'" + member->member.name + "' is a method; call it with '.', since '->' keeps its C "
                                  "meaning (spec 4.2)");
        member->sem = _types.unknown();

        return member->sem;
    }

    if (found.outcome == MemberLookup::Outcome::Bound) {
        return bound_method_call_type(call, found);
    }

    if (found.outcome == MemberLookup::Outcome::Method) {
        const SemType *result = method_call_type(call, *found.function, found.owner);
        // Skip `self`, the one parameter a static function called with `.` (method_call_type's error) does not have.
        check_call_arguments(call, call->lhs->sem, found.function->decl->has_self, declaration_of(found.function));

        return result;
    }

    member->sem = found.outcome == MemberLookup::Outcome::Field ? view(found.field->type)
                  : found.untold != nullptr                        ? found.untold
                                                                   : _types.unknown();
    check_call_arguments(call, member->sem, 0, {});

    return function_result(member->sem);
}

/**
 * Record a call of impl function `function` on the receiver type `owner` through `.`, with its receiver (spec 3.4 step
 * 6, 4.1 rule 4), and with its type arguments for a generic one (spec 8.6).
 */
const SemType *Checker::method_call_type(Expr *call, const Symbol &function, const SemType *owner) {
    Expr *member = call->lhs;
    // The function's type with its type arguments, also for a static one, whose arguments are checked; none after an
    // error in them, as for a call by name (spec 8.6).
    const SemType *type = generic_call_type(call, member->name, member->member.loc, function, owner);
    member->sem = type != nullptr ? type : _types.unknown();

    if (!function.decl->has_self) {
        // A Cove struct is named before `::`; any other type, a C struct named by its tag included, through a typedef
        // (spec 3.4, 3.7, 3.8).
        const std::string &type_name = function.impl->type->name;
        bool named = function.impl->type->type == nullptr && !type_name.starts_with("struct ");
        std::string as = named ? "'" + type_name + "::" + function.name + "()'"
                               : "'Self::" + function.name + "()' in its impls or through a typedef";
        error(member->member.loc, "'" + function.name + "' is a static function of '" +
                                      impl_type_spelling(*function.impl->type) + "'; call it as " + as + " (spec 3.1)");

        return _types.unknown();
    }

    if (type == nullptr) {
        return _types.unknown();
    }

    call->method = &function;
    note_impl_call(member->member, &function);
    call->receiver = receiver_kind(member);
    check_const_receiver(receiver_quals(member), *function.decl, function.impl, function.impl->trait,
                         member->member.loc);

    return type->kind == SemKind::Function ? type->base : _types.unknown();
}

/**
 * The type of impl function `function` in `call` (spec 8.6, 8.7): its declared type, with a generic impl's parameters
 * bound to the arguments of the instance `receiver` and its own to those written in `written`, whose count is checked
 * at `loc`, or else inferred from the call's arguments (spec 8.3), each checked against its bounds, and the instance
 * recorded as the call's receiver_type. Null after an error.
 */
const SemType *Checker::generic_call_type(Expr *call, NamePath &written, const Loc &loc, const Symbol &function,
                                          const SemType *receiver) {
    const SemType *type = decl_type(function.decl);
    bool generic_impl = function.impl_type_params() != nullptr;
    std::optional<std::vector<const SemType *>> decided = impl_arguments(_impls, _types, *function.impl, receiver);

    if (!decided.has_value()) {
        report_undecided_parameter(*function.impl, receiver, loc, impl_function_spelling(function));

        return nullptr;
    }

    std::vector<const SemType *> args = std::move(*decided);
    // Own type arguments left out are inferred from the call's arguments (spec 8.3).
    bool own_usable = written.type_args.empty() && !function.decl->type_params.empty()
                          ? infer_type_args(*call, _types.substitute(type, bind_function_type_args(function, args)),
                                            function.decl->type_params, *declaration_of(&function),
                                            written.type_arg_types)
                          : own_type_arguments(written, loc, function.name, function.decl->type_params) &&
                                fill_type_defaults(function, written.type_arg_types, _types);

    if (!own_usable) {
        return nullptr;
    }

    if (!function.is_generic()) {
        return type;
    }

    args.insert(args.end(), written.type_arg_types.begin(), written.type_arg_types.end());
    check_function_bounds(function, args, loc);
    call->receiver_type = generic_impl ? receiver : nullptr;

    return _types.substitute(type, bind_function_type_args(function, args));
}

/**
 * Lower the type arguments written in `written` for function `name`, whose own type parameters are `own`, reporting a
 * count fewer than those before their defaults or more than all of them at `loc` (spec 8.2, 8.6). Returns false after
 * an error.
 */
bool Checker::own_type_arguments(NamePath &written, const Loc &loc, const std::string &name,
                                 const std::vector<TypeParam> &own) {
    check_type_args(written.type_args);
    size_t given = written.type_args.size();

    if (given < required_type_args(own) || given > own.size()) {
        error(loc, "'" + name + "' " +
                       (own.empty() ? "is not generic, so it takes no type arguments"
                                    : "takes " + expected_type_args(own) + ", but " + std::to_string(given) +
                                          (given == 1 ? " was" : " were") + " given") +
                       " (spec 8.6)");

        return false;
    }

    return lower_type_args(written.type_args, written.type_arg_types);
}

/**
 * The type of `x.m(args)` where `x` is a `T` and a bound of T declares `m` (spec 8.7): the trait's declaration with
 * `Self` as T and its own type parameters as the written arguments, or those inferred from the call's (spec 8.3). The
 * impl function is picked while the copy prints.
 */
const SemType *Checker::bound_method_call_type(Expr *call, const MemberLookup &found) {
    Expr *member = call->lhs;
    const std::string &name = member->member.name;
    const NamePath &bound = *found.bound;
    const Symbol &trait = *bound.sym;
    const OperatorTrait *row = find_operator_trait(trait);
    member->sem = _types.unknown();

    if (!callable_on_bound(trait)) {
        error(member->member.loc, "'" + name + "' of trait '" + trait.name + "' is reached through its operator, as " +
                                      "in 'a " + std::string(row->op) + " b' (spec 8.8)");

        return _types.unknown();
    }

    if (!found.declared->has_self) {
        error(member->member.loc, "'" + name + "' is a static function of trait '" + trait.name + "'; a generic body " +
                                      "cannot call a bound's static functions yet (spec 8.7)");

        return _types.unknown();
    }

    // Key's compare_key is Ord's compare on an own key, which its form then needs (spec 8.8).
    bool compares_key = is_key_trait(trait) && name == "compare_key" && !bound.type_arg_types.empty();
    bool three_way = row != nullptr || compares_key;
    const SemType *form = compares_key ? bound.type_arg_types.front() : nullptr;
    const std::string &param = found.bound_type->param->name.name;

    if (form != nullptr && !is_unknown(form) &&
        !satisfies(_impls, _types, form, *trait.module->scope.find_own("Ord"), {}, nullptr)) {
        error(member->member.loc, "'" + name + "' on '" + param + "' needs its key form '" + describe_type(form) +
                                      "' to satisfy 'Ord' from std::ops (spec 8.8)");

        return _types.unknown();
    }

    if (three_way && _statement == nullptr) {
        error(member->member.loc, "'" + name + "' on '" + param + "' reads both values into temporaries, so it is " +
                                      "allowed only in a function body (spec 8.8)");

        return _types.unknown();
    }

    const std::vector<TypeParam> &own = found.declared->type_params;

    // Own type arguments left out are inferred from the call's arguments, `Self` being the bounded type and the trait's
    // parameters the bound's arguments (spec 8.3).
    const SemType *self = _types.without_quals(found.bound_type);
    Substitution outer = bind_trait_params(*trait.trait_def, self, bound.type_arg_types);
    bool own_usable = member->name.type_args.empty() && !own.empty()
                          ? infer_type_args(*call, _types.substitute(decl_type(found.declared), outer), own,
                                            *found.declared, member->name.type_arg_types)
                          : own_type_arguments(member->name, member->member.loc, name, own);

    if (!own_usable) {
        return _types.unknown();
    }

    check_bounds(own, member->name.type_arg_types, member->member.loc, trait.name + "::" + name, outer);
    outer.merge(bind_type_params(own, member->name.type_arg_types));
    member->sem = _types.substitute(decl_type(found.declared), outer);
    call->bound_trait = &trait;
    call->receiver_type = self;
    call->receiver = receiver_kind(member);
    note_copy_use(CopyUse{nullptr, &trait, name, call->receiver_type, member->name.type_arg_types, member->member.loc});

    // Ord's compare or Key's compare_key: a copy for a type with C's ops::Ord reads both values once (spec 8.8).
    if (three_way) {
        hold_temporary(call, VALUE_TEMPORARY, call->receiver_type);
        hold_temporary(call, ADDRESS_TEMPORARY, call->receiver_type);
    }

    note_self_pointers(call, *found.declared, found.bound_type, trait);
    check_const_receiver(receiver_quals(member), *found.declared, nullptr, &trait, member->member.loc);
    check_call_arguments(call, member->sem, 1, found.declared);

    return function_result(member->sem);
}

/** The type of `Tr::m(p, args)`: method `m` of `Tr`'s impl for the type `p` points to (spec 3.4). */
const SemType *Checker::trait_call_type(Expr *call) {
    Expr *callee = call->lhs;
    const Symbol &trait = *callee->name.sym;
    callee->sem = _types.unknown();

    for (Expr *arg : call->args) {
        check_expr(arg);
    }

    if (call->args.empty()) {
        error(callee->loc, "'" + callee->name.spelling() + "' needs the receiver as its first argument (spec 3.4)");

        return _types.unknown();
    }

    // The receiver must be a `T *` exactly, `T` a type Cove can see, whose functions functions_of gives (spec 3.8); no
    // auto-deref and no implicit `&` (a scaffold choice).
    const Expr *first = call->args.front();
    const SemType *receiver = _types.decayed(first->sem);
    const Expr *address = strip_parens(first);
    bool addressed = address->kind == ExprKind::Unary && address->op == "&";    // `&h.v` is a `Vec *` in a const `h` too

    if (receiver->kind != SemKind::Pointer || is_unknown(receiver->base)) {
        error(first->loc, "the first argument of '" + callee->name.spelling() + "' must be a pointer to a type that "
                          "implements '" + trait.name + "', but it has type '" + describe_type(first->sem) +
                          "' (spec 3.4)");

        return _types.unknown();
    }

    // A type parameter has no impl of its own; its bounds' methods are called as methods (spec 8.7).
    if (receiver->base->kind == SemKind::Param) {
        error(first->loc, "'" + callee->name.spelling() + "' cannot be called through a pointer to type parameter '" +
                              receiver->base->param->name.name + "'; call it as 'p." +
                              callee->name.segments.back().name + "()', which calls the bound's method (spec 8.7)");

        return _types.unknown();
    }

    const TraitFunctions *implemented = functions_of(_impls, receiver->base).implemented(trait);
    const std::string &name = callee->name.segments.back().name;
    const ImplInfo *scope = implemented != nullptr ? implemented->scope_of(name) : nullptr;

    if (scope == nullptr || !impl_in_scope(*_module, *scope->module)) {
        report_missing_trait_impl(call, receiver->base, trait, scope);

        return _types.unknown();
    }

    // A missing function was already reported by trait conformance.
    if (implemented->find(name) == nullptr) {
        return _types.unknown();
    }

    const Symbol &function = *implemented->find(name);
    const SemType *self = _types.without_quals(receiver->base);

    // `Tr<A>::m(p)`: the type `p` points to must implement `Tr` with the arguments written (spec 3.4).
    if (!callee->name.head_type_args.empty()) {
        std::vector<const SemType *> written;
        check_type_args(callee->name.head_type_args);
        lower_type_args(callee->name.head_type_args, written);
        // A type that does not decide the impl's parameters reaches generic_call_type's error.
        std::optional<std::vector<const SemType *>> implemented_args = implemented->arguments(_impls, _types, self);

        if (implemented_args.has_value() && !same_arguments(written, *implemented_args)) {
            error(callee->loc, "'" + describe_type(receiver->base) + "' implements '" + trait.name +
                                   spelled_args(*implemented_args) + "', not '" + trait.name + spelled_args(written) +
                                   "' (spec 3.4)");

            return _types.unknown();
        }
    }

    const SemType *type = generic_call_type(call, callee->name, callee->loc, function, self);

    if (type == nullptr) {
        return _types.unknown();
    }

    callee->sem = type;
    call->method = &function;
    note_impl_call(Ident{callee->name.spelling(), callee->loc}, &function);
    check_const_receiver(addressed ? object_quals(address->lhs) : receiver->base->quals, *function.decl, function.impl,
                         &trait, first->loc);
    check_call_arguments(call, type, 0, declaration_of(&function));

    return function_result(type);
}

/** `Tr::m(p)` where the type `p` points to has no impl of `Tr`, or one this file cannot see (spec 3.4, 3.5). */
void Checker::report_missing_trait_impl(const Expr *call, const SemType *type, const Symbol &trait,
                                        const ImplInfo *impl) {
    const Expr *first = call->args.front();
    error_out_of_scope(*_module, first->loc,
                       "'" + describe_type(type) + "' does not implement trait '" + trait.name + "'",
                       call->lhs->name.segments.back().name, impl != nullptr ? impl->module : nullptr);

    if (impl == nullptr && trait.trait_def->type_params.empty()) {
        offer_impl(_program, *_module, first->loc, _types.without_quals(type), trait, {});
    }
}

/**
 * An operator trait's operator with a `T` operand (spec 8.8): both operands must have type T, a bound of which must be
 * the trait (O2, O1). Operand types come without qualifiers.
 */
const SemType *Checker::bounded_operator_type(Expr *expr, const OperatorTrait &entry, const SemType *lhs,
                                              const SemType *rhs) {
    const TypeParam &param = *(lhs->kind == SemKind::Param ? lhs : rhs)->param;
    std::string op = std::string(entry.op);

    if (lhs != rhs) {
        error(expr->loc, "both operands of '" + op + "' must have type '" + param.name.name + "' (spec 8.8)");

        return _types.unknown();
    }

    for (const NamePath &bound : param.bounds) {
        const OperatorTrait *row = bound.sym != nullptr ? find_operator_trait(*bound.sym) : nullptr;

        if (row != nullptr && row->trait == entry.trait) {
            return record_operator(expr, entry, *bound.sym, lhs, nullptr);
        }
    }

    std::string trait = std::string(entry.trait);
    error(expr->loc, "'" + op + "' on type parameter '" + param.name.name + "' needs the bound '" + trait +
                         "' from std::ops, as in '<" + param.name.name + ": ops::" + trait + ">' (spec 8.8)");

    return _types.unknown();
}

/**
 * The struct a comparison with a struct operand calls (spec 8.8): `Str` when its struct operands are each of a type
 * with an impl of std::string's `AsStr`, `Str` included, and are not both of one type with an impl of its trait, each
 * operand of such a type but `Str` made its view (view_as_str); else `type`, which operator_struct picked.
 */
const SemType *Checker::compared_struct(Expr *expr, const OperatorTrait &entry, const SemType *type) {
    auto own = [this](const Expr *e) { return _types.without_quals(e->sem); };
    auto as_str = [&](const Expr *e) { return find_as_str_functions(functions_of(_impls, own(e))); };
    auto string = [&](const Expr *e) { return operator_struct(own(e), nullptr) == nullptr || as_str(e) != nullptr; };
    bool own_impl = own(expr->lhs) == own(expr->rhs) &&
                    find_operator_functions(functions_of(_impls, type), entry.trait) != nullptr;

    if (!entry.compares || own_impl || !string(expr->lhs) || !string(expr->rhs)) {
        return type;
    }

    // Made at the operator, so no name of the operand shares the member's place (index accesses, spec 8.8).
    for (Expr **operand : {&expr->lhs, &expr->rhs}) {
        if (view_as_str(*operand, expr->loc)) {
            type = (*operand)->sem;
        }
    }

    return type;
}

/**
 * An operator trait's operator with an operand of the struct `type`, which operator_struct picks and compared_struct
 * makes `Str` for a comparison of string types: an impl of the trait must apply to it (O3), and each other operand
 * converts to it as if by assignment (spec 7.7, 8.8).
 */
const SemType *Checker::struct_operator_type(Expr *expr, const OperatorTrait &entry, const SemType *type) {
    const SemType *picked = type;
    type = compared_struct(expr, entry, type);
    const TraitFunctions *implemented = find_operator_functions(functions_of(_impls, type), entry.trait);

    if (implemented == nullptr ||
        !satisfies(_impls, _types, type, *implemented->impl->trait, {}, module_bound_impls())) {
        error(expr->loc, "'" + std::string(entry.op) + "' on '" + describe_type(type) + "' needs an impl of '" +
                             std::string(entry.trait) + "' from std::ops that applies to it (spec 8.8)");

        return _types.unknown();
    }

    std::string view = type != picked ? ", '" + describe_type(picked) + "' through its 'as_str()'" : "";

    // Each operand converts to `type` as a call's argument does, so a string literal beside a `Str` becomes one (spec
    // 7.7, 8.8); an operand of that type already needs nothing.
    for (Expr *operand : {expr->lhs, expr->rhs}) {
        if (_types.without_quals(operand->sem) != type && convert_value(operand, type, operand->loc)) {
            note(expr->loc, "'" + std::string(entry.op) + "' on '" + describe_type(type) + "' calls '" +
                                std::string(entry.method) + "' of its impl of '" + std::string(entry.trait) +
                                "' from std::ops, which takes two '" + describe_type(type) + "' values" + view +
                                " (spec 8.8)");

            return _types.unknown();
        }
    }

    return record_operator(expr, entry, *implemented->impl->trait, type, implemented->find(std::string(entry.method)));
}

/**
 * Record an operator as a call of `trait`'s function on `type` (spec 8.8): each operand is passed by address when it is
 * an lvalue qualified at most `const`, since the trait's function and its parameter are const, and copied otherwise. A
 * copy whose type arguments add other qualifiers copies too. `function` is the trait's function a struct has, recorded
 * as called (note_impl_call), null on a type parameter.
 */
const SemType *Checker::record_operator(Expr *expr, const OperatorTrait &entry, const Symbol &trait,
                                        const SemType *type, const Symbol *function) {
    auto addressable = [](const Expr *e) { return is_lvalue(e) && (object_quals(e) & ~QUAL_CONST) == 0; };
    expr->bound_trait = &trait;
    expr->receiver_type = type;
    std::string method(entry.method);
    note_impl_call(Ident{trait.name + "::" + method, expr->loc}, function);
    note_copy_use(CopyUse{nullptr, &trait, method, type, {}, expr->loc});
    expr->receiver = addressable(expr->lhs) ? ReceiverKind::Address : ReceiverKind::Temporary;
    expr->rhs_receiver = addressable(expr->rhs) ? ReceiverKind::Address : ReceiverKind::Temporary;

    return entry.compares ? _types.builtin(BuiltinKind::Int) : type;
}

} // namespace cove
