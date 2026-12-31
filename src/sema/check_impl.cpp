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
// emitter (CallDetails::callee, Expr::receiver).

namespace cove {

bool names_variable(const Expr *expr) {
    const NamePath &name = expr->name;

    if (expr->kind != ExprKind::Name) {
        return false;
    }

    if (name.to.decl() != nullptr) {
        return (name.to.decl()->group->storage & STORAGE_TYPEDEF) == 0;
    }

    const Symbol *sym = name.to.sym();
    const CName *c = name.to.c_name();

    return name.to.param() != nullptr || (sym != nullptr && sym->kind == SymbolKind::Variable) ||
           (c != nullptr && c->kind == CKind::Variable);
}

namespace {

/** The end of a writable method's name whose read-only twin has the name without it (docs/std/README.md). */
constexpr std::string_view MUT_SUFFIX = "_mut";

} // namespace

/**
 * True for an lvalue that has an address, for the expression kinds the AST has; any other receiver is copied (spec 3.4
 * step 6). A bit-field has none (C23 6.5.4.2), nor a vector's lane, as clang has it, and a swizzle of several lanes is
 * a new vector (7.11). A C variable is one, and a macro or a macro call is one when C takes the address of its
 * expansion, as libclang answers (CName::addressable, Expr::addressable).
 */
bool is_lvalue(const Expr *expr) {
    if (is_lane(strip_parens(expr)) || is_bit_field(expr)) {
        return false;
    }

    if (expr->kind == ExprKind::Name) {
        const CName *c = expr->name.to.c_name();

        bool addressable =
            expr->name.rare->expansion_locals.empty() ? c != nullptr && c->addressable : expr->addressable;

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
    return is_struct(left) ? left : is_struct(right) ? right : nullptr;
}

const SemType *member_object(const Expr *member) {
    const SemType *object = member->lhs->sem;

    for (int i = 0; i < std::max(member->auto_derefs, member->op == "." ? 0 : 1); i++) {
        object = object->base;
    }

    return object;
}

namespace {

/** How `x` in `x.m()` is passed as `self` (spec 3.4 step 6, 4.1 rule 4). */
ReceiverKind receiver_kind(const Expr *member) {
    if (member->auto_derefs > 0) {
        return ReceiverKind::Pointer;
    }

    return is_lvalue(member->lhs) ? ReceiverKind::Address : ReceiverKind::Temporary;
}

/**
 * The qualifiers of the object `x.m()` passes to `self` (spec 3.4 step 6): none for a copy of a receiver that is not an
 * lvalue, else those of the object the member is looked up in.
 */
uint8_t receiver_quals(const Expr *member) {
    return receiver_kind(member) == ReceiverKind::Temporary ? 0 : member_object(member)->quals;
}

/** What `receiver` is when C can write to it but not take its address, so that `self` gets a copy; else null. */
const char *copied_object(const Expr *receiver) {
    return is_bit_field(receiver) ? "a bit-field" : is_lane(strip_parens(receiver)) ? "a vector's lane" : nullptr;
}

} // namespace

/** Check every impl block before any function body, so conformance errors come first. */
void Checker::check_impls() {
    for (const ImplInfo &impl : _impls.all) {
        Enter own(*this, {.module = impl.module});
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
            const Symbol *function = item->decl != nullptr ? item->decl->sym : nullptr;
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
}

/**
 * Each parameter of `impl` after its struct's must be one that a bound decides from them (spec 8.6): the bound step,
 * run on the impl's own parameters, must leave none open. An impl whose bound names no trait was reported already.
 */
void Checker::check_decided_parameters(const ImplInfo &impl) {
    const std::vector<TypeParam> &params = impl.decl->type_params;
    std::vector<const SemType *> args = decided_arguments(_impls, _types, impl, impl_type(_types, *impl.decl));
    bool unresolved = std::ranges::any_of(params, [](const TypeParam &param) {
        return std::ranges::any_of(param.bounds, [](const NamePath &bound) { return bound.to.sym() == nullptr; });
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
        if (const Decl *decl = item->decl; decl != nullptr) {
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
        if (const Decl *declared = item->decl; declared != nullptr) {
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
        if (const Decl *defined = item->decl; defined != nullptr) {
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

    // A type argument in error was reported at the impl's head.
    if (!std::ranges::any_of(impl.decl->trait.type_arg_types, after_error) &&
        !same_signature(declared, defined, trait_binding)) {
        error(defined.name.loc, "'" + name + "' does not match trait '" + trait + "': the trait declares '" +
                                    describe_type(_types.substitute(decl_type(&declared), trait_binding)) +
                                    "', this impl defines '" + describe_type(decl_type(&defined)) + "' (spec 3.3)");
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
 * @param copied - what the receiver is when its copy would lose what the method writes (copied_object); else null.
 */
void Checker::check_const_receiver(uint8_t quals, const Decl &method, const ImplInfo *impl, const Symbol *trait,
                                   const Loc &loc, const char *copied) {
    if (((quals & QUAL_CONST) == 0 && copied == nullptr) || method.const_self) {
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

    error(loc, "method '" + name + "' is not const, so it cannot be called on " +
                   (copied != nullptr ? copied + std::string(", which has no address: 'self' would point to a copy")
                                      : "a const receiver") +
                   hint + (copied != nullptr ? " (spec 3.4)" : " (spec 3.1)"));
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
                       return x.to.sym() == y.to.sym() &&
                              same_arguments(_types.substitute_all(x.type_arg_types, trait),
                                             _types.substitute_all(y.type_arg_types, own));
                   });
               });
    });
}

/**
 * The type of `x.m(args)` or `x->m(args)`: a method call, or a call through a field (spec 3.4); a call made with its
 * callee set (make_view) calls that function. `member` is the callee without its parentheses, which go around a
 * method's name, as `(x.m)(args)` prints the impl function's C name, and stay around a field, where they keep a macro
 * from expanding.
 */
const SemType *Checker::member_call_type(Expr *call, Expr *member) {
    check_unread(member->lhs);

    // Before the member, so that the fix that creates it knows their types.
    for (Expr *arg : call->args) {
        check_expr(arg);
    }

    // A call made bound to its function, a comparison's view (spec 8.8), looks up no name.
    const Symbol *made = call->called->callee.function();
    MemberLookup found = made == nullptr ? find_member(member, true, member == call->lhs)
                                         : MemberLookup{.outcome = MemberLookup::Outcome::Method,
                                                        .function = made,
                                                        .owner = _types.without_quals(member->lhs->sem)};

    bool method = found.outcome == MemberLookup::Outcome::Method || found.outcome == MemberLookup::Outcome::Bound;

    if (method && member->op == "->") {
        const auto &[name, loc] = member->access->member;
        error(loc, "'" + name + "' is a method; call it with '.', since '->' keeps its C meaning (spec 4.2)");
        member->sem = _types.unknown();

        return member->sem;
    }

    call->lhs = method ? member : call->lhs;

    if (found.outcome == MemberLookup::Outcome::Bound) {
        return bound_method_call_type(call, found);
    }

    if (found.outcome == MemberLookup::Outcome::Method) {
        const SemType *result = method_call_type(call, *found.function, found.owner);
        // Skip `self`, the one parameter a static function called with `.` (method_call_type's error) does not have.
        check_call_arguments(call, call->lhs->sem, found.function->decl->has_self, declaration_of(found.function));

        return result;
    }

    member->sem = found.outcome == MemberLookup::Outcome::Field ? field_type(member, *found.field)
                  : found.untold != nullptr                        ? found.untold
                                                                   : _types.unknown();

    for (Expr *callee = call->lhs; callee != member; callee = callee->lhs) {
        callee->sem = member->sem;
    }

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
    const SemType *type = generic_call_type(call, member->name, member->access->member.loc, function, owner);
    member->sem = type != nullptr ? type : _types.unknown();

    if (!function.decl->has_self) {
        // A Cove struct is named before `::`; any other type, a C struct named by its tag included, through a typedef
        // (spec 3.4, 3.7, 3.8).
        const std::string &type_name = function.impl->type->name;
        bool named = function.impl->type->type == nullptr && !type_name.starts_with("struct ");
        std::string as = named ? "'" + type_name + "::" + function.name + "()'"
                               : "'Self::" + function.name + "()' in its impls or through a typedef";
        error(member->access->member.loc, "'" + function.name + "' is a static function of '" +
                                              impl_type_spelling(*function.impl->type) + "'; call it as " + as +
                                              " (spec 3.1)");

        return _types.unknown();
    }

    if (type == nullptr) {
        return _types.unknown();
    }

    call->called.edit().callee = {.kind = Callee::Kind::Method,
                                  .sym = &function,
                                  .declaration = declaration_of(&function),
                                  .receiver_type = owner};
    note_impl_call(member->access->member, &function);
    call->receiver = receiver_kind(member);
    check_const_receiver(receiver_quals(member), *function.decl, function.impl, function.impl->trait,
                         member->access->member.loc, copied_object(member->lhs));

    return type->kind == SemKind::Function ? type->base : _types.unknown();
}

/**
 * The type of impl function `function` in `call` (spec 8.6, 8.7): its declared type, with a generic impl's parameters
 * bound to the arguments of the instance `receiver` and its own to those written in `written`, whose count is checked
 * at `loc`, or else inferred from the call's arguments (spec 8.3), each checked against its bounds. Null after an
 * error.
 */
const SemType *Checker::generic_call_type(Expr *call, NamePath &written, const Loc &loc, const Symbol &function,
                                          const SemType *receiver) {
    const SemType *type = decl_type(function.decl);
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
                                            written.type_arg_types.edit())
                          : own_type_arguments(written, loc, function.name, function.decl->type_params) &&
                                fill_type_defaults(function, written.type_arg_types.edit(), _types);

    if (!own_usable) {
        return nullptr;
    }

    if (!function.is_generic()) {
        return type;
    }

    args.insert(args.end(), written.type_arg_types.begin(), written.type_arg_types.end());
    check_function_bounds(function, args, loc);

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

    return lower_type_args(written.type_args, written.type_arg_types.edit());
}

/**
 * The type of `x.m(args)` where `x` is a `T` and a bound of T declares `m` (spec 8.7): the trait's declaration with
 * `Self` as T and its own type parameters as the written arguments, or those inferred from the call's (spec 8.3). The
 * impl function is picked while the copy prints.
 */
const SemType *Checker::bound_method_call_type(Expr *call, const MemberLookup &found) {
    Expr *member = call->lhs;
    const auto &[name, loc] = member->access->member;
    const NamePath &bound = *found.bound;
    const Symbol &trait = *bound.to.sym();
    const OperatorTrait *row = find_operator_trait(trait);
    member->sem = _types.unknown();

    if (!callable_on_bound(trait)) {
        error(loc, "'" + name + "' of trait '" + trait.name + "' is reached through its operator, as " +
                       "in 'a " + std::string(row->op) + " b' (spec 8.8)");

        return _types.unknown();
    }

    if (!found.declared->has_self) {
        error(loc, "'" + name + "' is a static function of trait '" + trait.name + "'; a generic body " +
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
        error(loc, "'" + name + "' on '" + param + "' needs its key form '" + describe_type(form) +
                       "' to satisfy 'Ord' from std::ops (spec 8.8)");

        return _types.unknown();
    }

    if (three_way && _at.statement == nullptr) {
        error(loc, "'" + name + "' on '" + param + "' reads both values into temporaries, so it is " +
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
                                            *found.declared, member->name.type_arg_types.edit())
                          : own_type_arguments(member->name, loc, name, own);

    if (!own_usable) {
        return _types.unknown();
    }

    check_bounds(own, member->name.type_arg_types, loc, trait.name + "::" + name, outer);
    outer.merge(bind_type_params(own, member->name.type_arg_types));
    member->sem = _types.substitute(decl_type(found.declared), outer);
    call->called.edit().callee = {
        .kind = Callee::Kind::Bound, .sym = &trait, .declaration = found.declared, .receiver_type = self};
    call->receiver = receiver_kind(member);

    // Ord's compare or Key's compare_key: a copy for a type with C's ops::Ord reads both values once (spec 8.8).
    if (three_way) {
        hold_temporary(call, VALUE_TEMPORARY, self);
        hold_temporary(call, ADDRESS_TEMPORARY, self);
    }

    note_self_pointers(call, *found.declared, found.bound_type, trait);
    check_const_receiver(receiver_quals(member), *found.declared, nullptr, &trait, loc, copied_object(member->lhs));
    check_call_arguments(call, member->sem, 1, found.declared);

    return function_result(member->sem);
}

/** The type of `Tr::m(p, args)`: method `m` of `Tr`'s impl for the type `p` points to (spec 3.4). */
const SemType *Checker::trait_call_type(Expr *call) {
    Expr *callee = call->lhs;
    const Symbol &trait = *callee->name.to.sym();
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

    if (scope == nullptr || !impl_in_scope(*_at.module, *scope->module)) {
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
    if (!callee->name.rare->head_type_args.empty()) {
        std::vector<const SemType *> written;
        check_type_args(callee->name.rare->head_type_args);
        lower_type_args(callee->name.rare->head_type_args, written);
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
    call->called.edit().callee = {.kind = Callee::Kind::Method,
                                  .sym = &function,
                                  .declaration = declaration_of(&function),
                                  .receiver_type = self};
    note_impl_call(Ident{callee->name.spelling(), callee->loc}, &function);
    check_const_receiver(receiver->base->quals, *function.decl, function.impl, &trait, first->loc);

    // Judged as the receiver, the first argument is not reported again as one that loses its `const` (spec 7.1).
    if (function.decl->has_self) {
        std::vector<const SemType *> params = type->params;
        params[0] = _types.pointer_to(_types.with_quals(params[0]->base, receiver->base->quals & QUAL_CONST));
        type = _types.function(type->base, std::move(params), type->variadic);
    }

    check_call_arguments(call, type, 0, declaration_of(&function));

    return function_result(type);
}

/** `Tr::m(p)` where the type `p` points to has no impl of `Tr`, or one this file cannot see (spec 3.4, 3.5). */
void Checker::report_missing_trait_impl(const Expr *call, const SemType *type, const Symbol &trait,
                                        const ImplInfo *impl) {
    const Expr *first = call->args.front();
    error_out_of_scope(*_at.module, first->loc,
                       "'" + describe_type(type) + "' does not implement trait '" + trait.name + "'" +
                           why_lacking(_impls, type, &trait),
                       call->lhs->name.segments.back().name,
                       impl != nullptr ? std::vector{impl->module->name} : std::vector<std::string>{});

    if (impl == nullptr && trait.trait_def->type_params.empty()) {
        offer_impl(_program, *_at.module, first->loc, _types.without_quals(type), trait, {});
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
        const OperatorTrait *row = bound.to.sym() != nullptr ? find_operator_trait(*bound.to.sym()) : nullptr;

        if (row != nullptr && row->trait == entry.trait) {
            return record_operator(expr, entry, *bound.to.sym(), lhs, nullptr);
        }
    }

    std::string trait = std::string(entry.trait);
    error(expr->loc, "'" + op + "' on type parameter '" + param.name.name + "' needs the bound '" + trait +
                         "' from std::ops, as in '<" + param.name.name + ": ops::" + trait + ">' (spec 8.8)");

    return _types.unknown();
}

/**
 * True if a comparison with an operand of the struct `type` compares `Str` views (spec 8.8): its struct operands are
 * each of a type with an impl of std::string's `AsStr`, `Str` included, and are not both of one type with an impl of
 * its trait.
 */
bool Checker::compares_views(const Expr *expr, const OperatorTrait &entry, const SemType *type) {
    auto own = [this](const Expr *e) { return _types.without_quals(e->sem); };
    auto view = [&](const Expr *e) { return find_std_functions(functions_of(_impls, own(e)), "std::string", "AsStr"); };
    auto string = [&](const Expr *e) { return !is_struct(own(e)) || view(e) != nullptr; };
    bool own_impl = own(expr->lhs) == own(expr->rhs) &&
                    find_operator_functions(functions_of(_impls, type), entry.trait) != nullptr;

    return entry.compares && !own_impl && string(expr->lhs) && string(expr->rhs);
}

/**
 * The struct a comparison with a struct operand calls (spec 8.8): `Str` for one of views (compares_views), each operand
 * of such a type but `Str` made its view (view_as_str); else `type`, which operator_struct picked.
 */
const SemType *Checker::compared_struct(Expr *expr, const OperatorTrait &entry, const SemType *type) {
    if (!compares_views(expr, entry, type)) {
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
 * True if `operand` can be the `type` of an operator between two types (spec 8.8) under `fit`: of that type, qualifiers
 * aside; also a number that `type` holds without loss, as beside a vector (fits_lanes), and a string literal for a
 * `Str` (spec 7.7); or any number for a number.
 */
bool Checker::takes_operand(const Expr *operand, const SemType *type, Fit fit) {
    const SemType *own = _types.without_quals(operand->sem);
    bool number = is_arithmetic(own) && is_arithmetic(type);

    return same_type(own, type) || (fit == Fit::AnyNumber && number) ||
           (fit == Fit::Lossless &&
            ((is_std_str(type) && converts_to_str(operand)) || (number && fits_lanes(operand, type))));
}

/**
 * Those of `impls` that take the operands of `expr`, by the first Fit up to `widest` under which one does: in its
 * order, or turned, for one that serves both orders, with `turn_any` for each.
 */
std::vector<TurnedImpl> Checker::impls_taking(const std::vector<const ImplInfo *> &impls, const Expr *expr, Fit widest,
                                              bool turn_any) {
    std::vector<TurnedImpl> found;

    for (Fit fit = Fit::Exact; found.empty() && fit <= widest; fit = static_cast<Fit>(static_cast<int>(fit) + 1)) {
        for (const ImplInfo *impl : impls) {
            const SemType *self = owner_type(_types, *impl->type);

            if (takes_operand(expr->lhs, self, fit) && takes_operand(expr->rhs, impl->other, fit)) {
                found.push_back({impl, false, self, impl->other});
            } else if ((turn_any || impl->both_orders) && takes_operand(expr->lhs, impl->other, fit) &&
                       takes_operand(expr->rhs, self, fit)) {
                found.push_back({impl, true, impl->other, self});
            }
        }
    }

    return found;
}

/**
 * The type of an operator between two types (spec 8.8), whose operand `type` is a struct: of the impl for exactly the
 * operands' types, else of the one they convert to without loss. Null where only an impl for two values of one struct
 * may take them (struct_operator_type); else, where none does, that is reported.
 */
const SemType *Checker::two_type_operator(Expr *expr, const OperatorTrait &entry, const SemType *type) {
    const TypeFunctions &functions = functions_of(_impls, type);
    std::vector<const ImplInfo *> impls = functions.operators;
    std::ranges::copy(functions.operators_from_right, std::back_inserter(impls));
    std::erase_if(impls, [&entry](const ImplInfo *impl) { return impl->trait->name != entry.trait; });
    std::vector<TurnedImpl> found = impls_taking(impls, expr, Fit::Lossless, false);
    const SemType *left = _types.without_quals(expr->lhs->sem);
    const SemType *right = _types.without_quals(expr->rhs->sem);
    bool one_struct = compares_views(expr, entry, type) ||
                      (same_type(left, right) && find_operator_functions(functions, entry.trait) != nullptr);

    if (impls.empty() || (found.empty() && one_struct)) {
        return nullptr;
    }

    if (found.size() != 1) {
        const SemType *read = is_unknown(left) || is_unknown(right) ? _types.unknown() : as_c_reads();

        if (read == nullptr) {
            report_no_impl(expr, entry, impls, !found.empty());
        }

        return read != nullptr ? read : _types.unknown();
    }

    const TurnedImpl &picked = found.front();
    auto function = picked.impl->defined.find(std::string(entry.method));

    // A missing function was already reported by trait conformance.
    if (function == picked.impl->defined.end()) {
        return _types.unknown();
    }

    module_bound_impls()->insert(picked.impl);
    record_operator(expr, entry, *picked.impl->trait, picked.turned ? picked.right : picked.left, function->second);
    Callee &callee = expr->called.edit().callee;
    callee.other_type = picked.impl->other;
    callee.turned = picked.turned;

    // A converted number or string literal is a value with no address of its own.
    auto convert = [this](Expr *operand, const SemType *to, ReceiverKind &passed) {
        passed = same_type(_types.without_quals(operand->sem), to) ? passed : ReceiverKind::Temporary;
        convert_value(operand, to, operand->loc);
    };

    convert(expr->lhs, picked.left, expr->receiver);
    convert(expr->rhs, picked.right, expr->rhs_receiver);
    const SemType *result = _types.without_quals(decl_type(function->second->decl)->base);

    return entry.compares ? _types.builtin(BuiltinKind::Int) : result;
}

/**
 * Report that not one of `impls`, those of `entry`'s trait for a struct operand of `expr` and another type, takes the
 * operands, or that `several` do (spec 8.8). When one lacks only the order, or only that a number keeps its value, the
 * error says so.
 */
void Checker::report_no_impl(const Expr *expr, const OperatorTrait &entry, const std::vector<const ImplInfo *> &impls,
                             bool several) {
    std::string types = " '" + describe_type(_types.without_quals(expr->lhs->sem)) + "' and '" +
                        describe_type(_types.without_quals(expr->rhs->sem)) + "'";
    std::string trait = " impl of '" + std::string(entry.trait) + "'";
    std::string method(entry.method);
    std::string text = " takes no" + types + ": no" + trait + " is for them";
    std::vector<TurnedImpl> in_other_order = impls_taking(impls, expr, Fit::Lossless, true);
    std::vector<TurnedImpl> casts = impls_taking(impls, expr, Fit::AnyNumber, false);
    const ImplInfo *unmarked = nullptr;  // the one `[[commutative]]` would make serve the operands

    if (several) {
        text = " has more than one" + trait + " that fits" + types + "; a cast picks one";
    } else if (in_other_order.size() == 1) {
        const ImplInfo *impl = in_other_order.front().impl;
        bool may_mark = entry.may_commute() && impl->module->in_source_root && impl->defined.contains(method);
        unmarked = may_mark ? impl : nullptr;
        text = " takes no" + types + ": the" + trait + " takes them in the other order" +
               (may_mark ? "; '[[commutative]]' before its '" + method + "' makes it serve both" : "");
    } else if (casts.size() == 1) {
        bool left = !takes_operand(expr->lhs, casts.front().left, Fit::Lossless);
        const Expr *number = left ? expr->lhs : expr->rhs;
        const SemType *to = left ? casts.front().left : casts.front().right;
        text = " does not convert the '" + describe_type(_types.without_quals(number->sem)) + "' to '" +
               describe_type(to) + "'" + needs_cast(number, to);
    }

    error(expr->loc, "'" + std::string(entry.op) + "'" + text + " (spec 8.8)");

    if (unmarked != nullptr) {
        offer(*unmarked->module, "Write [[commutative]] before '" + method + "'",
              {{.at = unmarked->defined.at(method)->decl->group->loc, .text = "[[commutative]] "}});
    }

    for (const ImplInfo *each : impls) {
        note(each->decl->loc, "this one takes '" + describe_type(owner_type(_types, *each->type)) + "' and '" +
                                  describe_type(each->other) + "'");
    }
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
        if (const SemType *read = as_c_reads()) {
            return read;
        }

        error(expr->loc, "'" + std::string(entry.op) + "' on '" + describe_type(type) + "' needs an impl of '" +
                             std::string(entry.trait) + "' from std::ops that applies to it (spec 8.8)");
        note_operands(OperatorForm::Binary, std::string(entry.op), expr->lhs, expr->rhs, expr->loc);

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

            // Where its element converts, convert_value has noted it.
            if (!element_converts(pointed_element(operand), type)) {
                note_operands(OperatorForm::Binary, std::string(entry.op), expr->lhs, expr->rhs, expr->loc);
            }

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
    auto addressable = [](const Expr *e) { return is_lvalue(e) && (e->sem->quals & ~QUAL_CONST) == 0; };
    std::string method(entry.method);
    expr->called.edit().callee = {.kind = function != nullptr ? Callee::Kind::Method : Callee::Kind::Bound,
                                  .sym = function != nullptr ? function : &trait,
                                  .declaration = find_trait_function(*trait.trait_def, method),
                                  .receiver_type = type};
    note_impl_call(Ident{trait.name + "::" + method, expr->loc}, function);
    expr->receiver = addressable(expr->lhs) ? ReceiverKind::Address : ReceiverKind::Temporary;
    expr->rhs_receiver = addressable(expr->rhs) ? ReceiverKind::Address : ReceiverKind::Temporary;

    return entry.compares ? _types.builtin(BuiltinKind::Int) : type;
}

/**
 * Have the `text_view` of `arg`, found under a `%s`, call the `as_str` of `found`, its type's (spec 7.6), or where a
 * type parameter decides that type, of what each copy finds, whose scope is not asked, as for a bound's (spec 8.7).
 */
void Checker::call_text_view(const Expr *arg, const TraitFunctions &found, const CallPlace &place) {
    Expr *view = arg->rare->text_view;
    bool in_copies = holds_param(arg->sem);

    if (view->sem != nullptr) {
        return;  // for another branch of the format or another copy
    }

    if (!in_copies) {
        check_view_scope(arg, found, "as_str", "Str");
    }

    const Symbol &trait = *found.impl->trait;
    view->called.edit().callee = {.kind = in_copies ? Callee::Kind::Bound : Callee::Kind::Method,
                                  .sym = in_copies ? &trait : found.find("as_str"),
                                  .declaration = find_trait_function(*trait.trait_def, "as_str"),
                                  .receiver_type = _types.without_quals(arg->sem)};
    view->receiver = receiver_kind(view->lhs);
    view->sem = decl_type(view->called->callee.declaration)->base;
    note_call(view, place);
}

} // namespace cove
