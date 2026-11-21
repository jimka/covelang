#include <algorithm>

#include "sema/check_internal.h"
#include "support/diag.h"

// The type checker's part of impl blocks and traits (spec 3): trait conformance and method/field clashes, checked
// before function bodies, and calls of impl functions through `x.m()` and `Tr::m(p)`, recorded on the call for the
// emitter (Expr::method, Expr::receiver).

namespace cove {

namespace {

/** True if `expr` names a variable or parameter. */
bool names_variable(const Expr *expr) {
    const NamePath &name = expr->name;

    if (name.local.decl != nullptr) {
        return (name.local.decl->group->storage & STORAGE_TYPEDEF) == 0;
    }

    return name.local.param != nullptr || (name.sym != nullptr && name.sym->kind == SymbolKind::Variable);
}

/** C's lvalue rules for the expression kinds the AST has; a non-lvalue receiver is copied (spec 3.4 step 6). */
bool is_lvalue(const Expr *expr) {
    if (expr->kind == ExprKind::Name) {
        return names_variable(expr);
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

/**
 * The `_Generic` selection a struct receiver comes from, looking through parentheses and `.` members that do not
 * auto-deref, or null. Whether the selected association is an lvalue is unknown to the frontend.
 */
const Expr *generic_root(const Expr *receiver) {
    while (receiver->kind == ExprKind::Paren || (receiver->kind == ExprKind::Member && receiver->op == "." &&
                                                 receiver->auto_derefs == 0)) {
        receiver = receiver->lhs;
    }

    return receiver->kind == ExprKind::Generic ? receiver : nullptr;
}

/** How `x` in `x.m()` is passed as `self` (spec 3.4 step 6, 4.1 rule 4). */
ReceiverKind receiver_kind(const Expr *member) {
    if (member->auto_derefs > 0) {
        return ReceiverKind::Pointer;
    }

    return is_lvalue(member->lhs) ? ReceiverKind::Address : ReceiverKind::Temporary;
}

} // namespace

/** Check every impl block before any function body, so conformance errors come first. */
void Checker::check_impls() {
    for (const ImplInfo &impl : _impls.all) {
        _module = impl.module;
        check_field_clashes(impl);

        if (impl.trait != nullptr) {
            check_trait_conformance(impl);

            continue;
        }

        // Each function of an impl on one instance that hides a function of its generic's impls must have the hidden
        // one's signature, with the instance's type arguments in it (spec 8.6): a generic body that calls it was
        // checked against it.
        const TagInfo *instance = impl.type->type != nullptr ? impl.type->type->tag : nullptr;

        for (const DeclGroup *item : impl.decl->items) {
            bool is_function = instance != nullptr && item->kind == GroupKind::Declarations;
            const Symbol *function = is_function ? item->decls.front()->sym : nullptr;
            const Symbol *hidden = function != nullptr ? hiding_function(_impls, *instance->sym, *function) : nullptr;
            Substitution substitution =
                hidden != nullptr ? bind_type_params(*hidden->impl_type_params(), instance->type_args) : Substitution{};

            if (hidden != nullptr && !same_signature(*hidden->decl, *function->decl, substitution)) {
                error(function->loc, "'" + function->name + "' for '" + impl.type->name + "' must have the signature " +
                                         "of the generic impl's '" + hidden->name + "': '" +
                                         describe_type(_types.substitute(decl_type(hidden->decl), substitution)) +
                                         "' (spec 8.6)");
            }
        }
    }

    _module = nullptr;
}

/** The type an impl's functions belong to: the struct, a generic impl's head `S<T>`, or one instance (spec 8.6). */
const SemType *Checker::impl_target_type(const ImplInfo &impl) {
    if (impl.type->type != nullptr) {
        return impl.type->type;
    }

    std::vector<const SemType *> params;

    for (const TypeParam &param : impl.decl->type_params) {
        params.push_back(_types.type_param(param));
    }

    TagInfo &tag = params.empty() ? _types.tag_for_symbol(*impl.type) : _types.instance_tag(*impl.type, params);

    return _types.tag_type(tag);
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

    Substitution own;

    for (size_t i = 0; i < actual.type_params.size(); i++) {
        own[&actual.type_params[i]] = _types.type_param(expected.type_params[i]);
    }

    return matches_trait_type(_types.substitute(decl_type(&expected), substitution),
                              _types.substitute(decl_type(&actual), own), nullptr, nullptr);
}

/** A method named like a field could never be called through `.`, since fields come first (spec 3.4). */
void Checker::check_field_clashes(const ImplInfo &impl) {
    const SemType *target = impl_target_type(impl);
    const std::vector<Field> *fields = is_record(target) ? fields_of(*target->tag) : nullptr;

    if (fields == nullptr) {
        return;
    }

    for (const DeclGroup *item : impl.decl->items) {
        for (const Decl *decl : item->decls) {
            bool clashes = std::any_of(fields->begin(), fields->end(),
                                       [&](const Field &field) { return field.name == decl->name.name; });

            if (decl->has_self && clashes) {
                error(decl->name.loc, "method '" + decl->name.name + "' has the same name as a field of '" +
                                          describe_type(target) + "' (spec 3.4)");
            }
        }
    }
}

/** Spec 3.3: the impl defines exactly the trait's functions, each matching its declaration. */
void Checker::check_trait_conformance(const ImplInfo &impl) {
    const TraitDecl &trait = *impl.trait->trait_def;

    for (const DeclGroup *item : trait.items) {
        for (const Decl *declared : item->decls) {
            auto it = impl.functions.find(declared->name.name);

            if (it != impl.functions.end()) {
                check_trait_function(impl, *declared, *it->second->decl);

                continue;
            }

            error(impl.decl->loc, "impl of trait '" + trait.name.name + "' for '" + impl.type->name + "' is missing '" +
                                      declared->name.name + "' (spec 3.3)");
            note(declared->name.loc, "'" + declared->name.name + "' is declared here");
        }
    }

    for (const DeclGroup *item : impl.decl->items) {
        for (const Decl *defined : item->decls) {
            if (find_trait_function(trait, defined->name.name) == nullptr) {
                error(defined->name.loc, "'" + defined->name.name + "' is not a function of trait '" + trait.name.name +
                                             "' (spec 3.3)");
            }
        }
    }
}

/** Compare one impl function with the trait's declaration: static-ness, then the type with `Self` as T. */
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

    const SemType *declared_type = decl_type(&declared);
    const SemType *defined_type = decl_type(&defined);
    TagInfo &placeholder = _types.trait_self(*impl.trait);
    TagInfo &target = *impl_target_type(impl)->tag;

    if (!matches_trait_type(declared_type, defined_type, &placeholder, &target)) {
        error(defined.name.loc, "'" + name + "' does not match trait '" + trait + "': the trait declares '" +
                                    describe_type(declared_type) + "', this impl defines '" +
                                    describe_type(defined_type) + "' (spec 3.3)");
    }
}

/** The type of `x.m(args)` or `x->m(args)`: a method call, or a call through a field (spec 3.4). */
const SemType *Checker::member_call_type(Expr *call) {
    Expr *member = call->lhs;
    MemberLookup found = find_member(member);

    for (Expr *arg : call->args) {
        check_expr(arg);
    }

    if (found.outcome == MemberLookup::Outcome::Method) {
        const SemType *result = method_call_type(call, *found.function, found.owner);
        check_argument_conversions(call->lhs->sem, call->args, 1);

        return result;
    }

    member->sem = found.outcome == MemberLookup::Outcome::Field ? found.field->type : _types.unknown();

    return function_result(member->sem);
}

/**
 * Record a call of impl function `function` of the struct `owner` through `.`, with its receiver (spec 3.4 step 6,
 * 4.1 rule 4), and with its type arguments for a generic one (spec 8.6).
 */
const SemType *Checker::method_call_type(Expr *call, const Symbol &function, TagInfo *owner) {
    Expr *member = call->lhs;
    const SemType *type = decl_type(function.decl);
    member->sem = type;

    if (member->op == "->") {
        error(member->member.loc, "'" + function.name + "' is a method; call it with '.', since '->' keeps its C "
                                  "meaning (spec 4.2)");

        return _types.unknown();
    }

    if (!function.decl->has_self) {
        // A C struct named only by its tag has no `T::f` form outside its impls (spec 3.7).
        const std::string &type_name = function.impl->type->name;
        std::string self_call = "'Self::" + function.name + "()' in its impls or through a typedef";
        std::string as = type_name.starts_with("struct ") ? self_call : "'" + type_name + "::" + function.name + "()'";
        error(member->member.loc, "'" + function.name + "' is a static function of '" +
                                      impl_type_spelling(*function.impl->type) + "'; call it as " + as + " (spec 3.1)");

        return _types.unknown();
    }

    if (member->auto_derefs == 0 && generic_root(member->lhs) != nullptr) {
        error(member->lhs->loc, "cannot call method '" + function.name + "' on a '_Generic' selection; store the "
                                "result in a variable first");

        return _types.unknown();
    }

    type = generic_method_type(call, function, owner);

    if (type == nullptr) {
        return _types.unknown();
    }

    call->method = &function;
    call->receiver = receiver_kind(member);

    return type->kind == SemKind::Function ? type->base : _types.unknown();
}

/**
 * The type of method `function` of `owner` in `call` (spec 8.6): its declared type, with a generic impl's parameters
 * bound to the owner instance's arguments and the method's own to the ones written after its name, kept in the
 * member's `name`, and the instance recorded as the call's receiver_type. Null after an error.
 */
const SemType *Checker::generic_method_type(Expr *call, const Symbol &function, TagInfo *owner) {
    Expr *member = call->lhs;
    const std::vector<TypeParam> *own = function.type_params();
    size_t given = member->name.type_args.size();
    size_t count = own != nullptr ? own->size() : 0;
    std::string counted = std::to_string(count) + (count == 1 ? " type argument" : " type arguments");

    if (given != count) {
        error(member->member.loc, "'" + function.name + "' " +
                                      (own == nullptr ? "is not generic, so it takes no type arguments"
                                                      : "takes " + counted + ", but " + std::to_string(given) +
                                                            (given == 1 ? " was" : " were") + " given") +
                                      " (spec 8.6)");

        return nullptr;
    }

    if (!lower_type_args(member->name.type_args, member->name.type_arg_types)) {
        return nullptr;
    }

    if (!function.is_generic()) {
        return member->sem;
    }

    bool generic_impl = function.impl_type_params() != nullptr;
    std::vector<const SemType *> args = generic_impl ? owner->type_args : std::vector<const SemType *>{};
    args.insert(args.end(), member->name.type_arg_types.begin(), member->name.type_arg_types.end());
    member->sem = _types.substitute(member->sem, bind_function_type_args(function, args));
    call->receiver_type = generic_impl ? _types.tag_type(*owner) : nullptr;

    return member->sem;
}

/** The type of `Tr::m(p, args)`: method `m` of `Tr`'s impl for the struct `p` points to (spec 3.4). */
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

    // The receiver must be a `T *` exactly; no auto-deref and no implicit `&` (a scaffold choice).
    const Expr *first = call->args.front();
    const SemType *receiver = _types.decayed(first->sem);
    bool points_to_tag = receiver->kind == SemKind::Pointer && receiver->base->kind == SemKind::Tag;
    const Symbol *type = points_to_tag ? impl_type_symbol(_impls, receiver->base) : nullptr;

    if (type == nullptr) {
        error(first->loc, "the first argument of '" + callee->name.spelling() + "' must point to a struct that "
                          "implements '" + trait.name + "', but it has type '" + describe_type(first->sem) +
                          "' (spec 3.4)");

        return _types.unknown();
    }

    const ImplInfo *impl = find_trait_impl(_impls, *type, trait);

    if (impl == nullptr || !impl_in_scope(*_module, *impl->module)) {
        report_missing_trait_impl(call, receiver->base, trait, impl);

        return _types.unknown();
    }

    auto it = impl->functions.find(callee->name.segments.back().name);

    // A missing function was already reported by trait conformance.
    if (it == impl->functions.end()) {
        return _types.unknown();
    }

    callee->sem = decl_type(it->second->decl);
    call->method = it->second;

    return callee->sem->kind == SemKind::Function ? callee->sem->base : _types.unknown();
}

/** `Tr::m(p)` where `p`'s struct has no impl of `Tr`, or one this file cannot see (spec 3.4, 3.5). */
void Checker::report_missing_trait_impl(const Expr *call, const SemType *type, const Symbol &trait,
                                        const ImplInfo *impl) {
    const Expr *first = call->args.front();
    std::string hint = impl != nullptr ? out_of_scope_hint(call->lhs->name.segments.back().name, *impl->module) : "";
    error(first->loc, "'" + describe_type(type) + "' does not implement trait '" + trait.name + "'" + hint);
}

} // namespace cove
