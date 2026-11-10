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
    switch (expr->kind) {
    case ExprKind::Name:
        return names_variable(expr);
    case ExprKind::Paren:
        return is_lvalue(expr->lhs);
    case ExprKind::Unary:
        return expr->op == "*";
    case ExprKind::Index:
    case ExprKind::CompoundLiteral:
    case ExprKind::StringLiteral:
        return true;
    case ExprKind::Member:
        return expr->op == "->" || expr->auto_derefs > 0 || is_lvalue(expr->lhs);
    case ExprKind::IntLiteral:
    case ExprKind::FloatLiteral:
    case ExprKind::CharLiteral:
    case ExprKind::BoolLiteral:
    case ExprKind::NullptrLiteral:
    case ExprKind::PostIncDec:
    case ExprKind::Binary:
    case ExprKind::Assign:
    case ExprKind::Conditional:
    case ExprKind::Comma:
    case ExprKind::Call:
    case ExprKind::Cast:
    case ExprKind::SizeofExpr:
    case ExprKind::SizeofType:
    case ExprKind::AlignofType:
    case ExprKind::Generic:
        return false;
    }

    return false;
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
    for (const ImplInfo &impl : _impls.all()) {
        _module = impl.module;
        check_field_clashes(impl);

        if (impl.trait != nullptr) {
            check_trait_conformance(impl);
        }
    }

    _module = nullptr;
}

/** A method named like a field could never be called through `.`, since fields come first (spec 3.4). */
void Checker::check_field_clashes(const ImplInfo &impl) {
    TagInfo &tag = _types.tag_for_symbol(*impl.type);
    const std::vector<Field> *fields = fields_of(tag);

    if (fields == nullptr) {
        return;
    }

    for (const DeclGroup *item : impl.decl->items) {
        for (const Decl *decl : item->decls) {
            bool clashes = std::any_of(fields->begin(), fields->end(),
                                       [&](const Field &field) { return field.name == decl->name.name; });

            if (decl->has_self && clashes) {
                error(decl->name.loc, "method '" + decl->name.name + "' has the same name as a field of '" +
                                          describe_type(_types.tag_type(tag)) + "' (spec 3.4)");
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
    TagInfo &target = _types.tag_for_symbol(*impl.type);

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
        return method_call_type(call, *found.function);
    }

    member->sem = found.outcome == MemberLookup::Outcome::Field ? found.field->type : _types.unknown();

    return function_result(member->sem);
}

/** Record a call of impl function `function` through `.`, with its receiver (spec 3.4 step 6, 4.1 rule 4). */
const SemType *Checker::method_call_type(Expr *call, const Symbol &function) {
    Expr *member = call->lhs;
    const SemType *type = decl_type(function.decl);
    member->sem = type;

    if (member->op == "->") {
        error(member->member.loc, "'" + function.name + "' is a method; call it with '.', since '->' keeps its C "
                                  "meaning (spec 4.2)");

        return _types.unknown();
    }

    if (!function.decl->has_self) {
        const std::string &type_name = function.impl->type->name;
        error(member->member.loc, "'" + function.name + "' is a static function of 'struct " + type_name +
                                      "'; call it as '" + type_name + "::" + function.name + "()' (spec 3.1)");

        return _types.unknown();
    }

    if (member->auto_derefs == 0 && generic_root(member->lhs) != nullptr) {
        error(member->lhs->loc, "cannot call method '" + function.name + "' on a '_Generic' selection; store the "
                                "result in a variable first");

        return _types.unknown();
    }

    call->method = &function;
    call->receiver = receiver_kind(member);

    return type->kind == SemKind::Function ? type->base : _types.unknown();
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
    const Symbol *type = points_to_tag ? receiver->base->tag->sym : nullptr;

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
