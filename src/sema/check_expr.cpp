#include <algorithm>
#include <cctype>

#include "sema/check_internal.h"
#include "support/diag.h"

namespace cove {

namespace {

/** Lowercase copy of `text`, for case-insensitive literal suffixes. */
std::string lowercase(const std::string &text) {
    std::string out = text;
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

    return out;
}

/** True if `text` ends with `suffix`. */
bool ends_with(const std::string &text, const std::string &suffix) {
    return text.size() >= suffix.size() && text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0;
}

/** True for pointer types. */
bool is_pointer(const SemType *type) {
    return type->kind == SemKind::Pointer;
}

/** True for the unknown type. */
bool is_unknown(const SemType *type) {
    return type->kind == SemKind::Unknown;
}

} // namespace

/** Give `expr` its semantic type, memoized in `expr->sem`; null in, null out. */
const SemType *Checker::check_expr(Expr *expr) {
    if (expr == nullptr) {
        return nullptr;
    }

    if (expr->sem != nullptr) {
        return expr->sem;
    }

    // Set first, so an expression that reaches itself (typeof of its own declaration) sees unknown.
    expr->sem = _types.unknown();
    expr->sem = compute_type(expr);

    return expr->sem;
}

/** Dispatch on the expression kind to the helper that computes its type. */
const SemType *Checker::compute_type(Expr *expr) {
    switch (expr->kind) {
    case ExprKind::Name:
        return name_type(expr->name);
    case ExprKind::IntLiteral:
    case ExprKind::FloatLiteral:
    case ExprKind::CharLiteral:
    case ExprKind::StringLiteral:
    case ExprKind::BoolLiteral:
    case ExprKind::NullptrLiteral:
        return literal_type(expr);
    case ExprKind::Paren:
    case ExprKind::PostIncDec:
        return operand_type(expr);
    case ExprKind::Unary:
        return unary_type(expr);
    case ExprKind::Binary:
        return binary_type(expr);
    case ExprKind::Assign:
        return assign_type(expr);
    case ExprKind::Conditional:
        return conditional_type(expr);
    case ExprKind::Comma:
        return comma_type(expr);
    case ExprKind::Call:
        return call_type(expr);
    case ExprKind::Index:
        return index_type(expr);
    case ExprKind::Member:
        return member_type(expr);
    case ExprKind::Cast:
    case ExprKind::CompoundLiteral:
        return cast_type(expr);
    case ExprKind::SizeofExpr:
    case ExprKind::SizeofType:
    case ExprKind::AlignofType:
        return sizeof_type(expr);
    case ExprKind::Generic:
        return generic_type(expr);
    }

    return _types.unknown();
}

/** The type of the single operand, for parentheses and postfix `++`/`--`. */
const SemType *Checker::operand_type(Expr *expr) {
    return check_expr(expr->lhs);
}

/** An assignment has the unqualified type of its left operand. */
const SemType *Checker::assign_type(Expr *expr) {
    const SemType *target = check_expr(expr->lhs);
    check_expr(expr->rhs);

    return _types.without_quals(target);
}

/** `sizeof` and `alignof` have unknown type (`size_t` is a C typedef); the operand is still checked. */
const SemType *Checker::sizeof_type(Expr *expr) {
    check_expr(expr->lhs);
    check_type_exprs(expr->type);

    return _types.unknown();
}

/** The type of a name from its resolved binding; unknown for names from C. */
const SemType *Checker::name_type(const NamePath &path) {
    if (path.sym != nullptr) {
        switch (path.sym->kind) {
        case SymbolKind::Variable:
            return decl_type(path.sym->definition != nullptr ? path.sym->definition : path.sym->decl);
        case SymbolKind::Function:
            return decl_type(path.sym->decl);
        case SymbolKind::EnumConstant:
            return _types.builtin(BuiltinKind::Int);
        case SymbolKind::Typedef:
        case SymbolKind::Tag:
            return _types.unknown();
        case SymbolKind::Trait:
            // A `Tr::m` that is called never gets here: trait_call_type types its callee.
            error(path.loc(), "'" + path.spelling() + "' must be called, with the receiver as its first argument (spec 3.4)");

            return _types.unknown();
        }
    }

    if (path.local.decl != nullptr) {
        return decl_type(path.local.decl);
    }

    if (path.local.param != nullptr) {
        return param_type(*path.local.param);
    }

    if (path.local.enumerator != nullptr) {
        return _types.builtin(BuiltinKind::Int);
    }

    return _types.unknown();
}

/** The type of an integer literal from its suffix; unknown for `_BitInt` literals. */
const SemType *Checker::integer_literal_type(const std::string &text) {
    std::string lower = lowercase(text);

    // `5wb` and `5uwb` are _BitInt literals, which this checker does not model.
    if (ends_with(lower, "wb")) {
        return _types.unknown();
    }

    size_t end = lower.size();
    int longs = 0;
    bool is_unsigned = false;

    while (end > 0 && (lower[end - 1] == 'u' || lower[end - 1] == 'l')) {
        longs += lower[end - 1] == 'l' ? 1 : 0;
        is_unsigned = is_unsigned || lower[end - 1] == 'u';
        end--;
    }

    if (longs == 0) {
        return _types.builtin(is_unsigned ? BuiltinKind::UnsignedInt : BuiltinKind::Int);
    }

    if (longs == 1) {
        return _types.builtin(is_unsigned ? BuiltinKind::UnsignedLong : BuiltinKind::Long);
    }

    return _types.builtin(is_unsigned ? BuiltinKind::UnsignedLongLong : BuiltinKind::LongLong);
}

/** The type of a floating literal from its suffix; unknown for decimal-float suffixes. */
const SemType *Checker::float_literal_type(const std::string &text) {
    std::string lower = lowercase(text);

    // Decimal floating suffixes (`df`, `dd`, `dl`) are not modelled.
    if (ends_with(lower, "df") || ends_with(lower, "dd") || ends_with(lower, "dl")) {
        return _types.unknown();
    }

    if (ends_with(lower, "f")) {
        return _types.builtin(BuiltinKind::Float);
    }

    return _types.builtin(ends_with(lower, "l") ? BuiltinKind::LongDouble : BuiltinKind::Double);
}

/** The type of a literal expression. */
const SemType *Checker::literal_type(const Expr *expr) {
    switch (expr->kind) {
    case ExprKind::IntLiteral:
        return integer_literal_type(expr->text);
    case ExprKind::FloatLiteral:
        return float_literal_type(expr->text);
    case ExprKind::CharLiteral:
        return expr->text.starts_with('\'') ? _types.builtin(BuiltinKind::Int) : _types.unknown();
    case ExprKind::StringLiteral:
        return expr->text.starts_with('"') ? _types.array_of(_types.builtin(BuiltinKind::Char)) : _types.unknown();
    case ExprKind::BoolLiteral:
        return _types.builtin(BuiltinKind::Bool);
    case ExprKind::NullptrLiteral:
        return _types.nullptr_type();
    case ExprKind::Name:
    case ExprKind::Paren:
    case ExprKind::Unary:
    case ExprKind::PostIncDec:
    case ExprKind::Binary:
    case ExprKind::Assign:
    case ExprKind::Conditional:
    case ExprKind::Comma:
    case ExprKind::Call:
    case ExprKind::Index:
    case ExprKind::Member:
    case ExprKind::Cast:
    case ExprKind::CompoundLiteral:
    case ExprKind::SizeofExpr:
    case ExprKind::SizeofType:
    case ExprKind::AlignofType:
    case ExprKind::Generic:
        break;
    }

    return _types.unknown();
}

/** The type of a prefix operator's result. */
const SemType *Checker::unary_type(Expr *expr) {
    const SemType *operand = check_expr(expr->lhs);
    const std::string &op = expr->op;

    if (op == "&") {
        return _types.pointer_to(operand);
    }

    if (op == "*") {
        if (operand->kind == SemKind::Pointer || operand->kind == SemKind::Array) {
            return operand->base;
        }

        return operand->kind == SemKind::Function ? operand : _types.unknown();
    }

    if (op == "!") {
        return _types.builtin(BuiltinKind::Int);
    }

    if (op == "++" || op == "--") {
        return operand;
    }

    return is_arithmetic(operand) ? _types.promoted(operand) : _types.unknown();
}

/** The type of `lhs + rhs` or `lhs - rhs`, with pointer arithmetic. */
const SemType *Checker::additive_type(const std::string &op, const SemType *lhs, const SemType *rhs) {
    const SemType *left = _types.decayed(lhs);
    const SemType *right = _types.decayed(rhs);

    if (op == "+") {
        if (is_pointer(left) != is_pointer(right)) {
            return is_pointer(left) ? left : right;
        }

        return _types.common_arithmetic(left, right);
    }

    if (is_pointer(left) || is_pointer(right)) {
        return is_pointer(left) && is_integer(right) ? left : _types.unknown();
    }

    return _types.common_arithmetic(left, right);
}

/** The type of a binary operator's result; comparisons and logical operators give `int`. */
const SemType *Checker::binary_type(Expr *expr) {
    const SemType *lhs = check_expr(expr->lhs);
    const SemType *rhs = check_expr(expr->rhs);
    const std::string &op = expr->op;

    if (op == "+" || op == "-") {
        return additive_type(op, lhs, rhs);
    }

    if (op == "<<" || op == ">>") {
        return is_integer(lhs) ? _types.promoted(lhs) : _types.unknown();
    }

    bool is_arithmetic_operator = op == "*" || op == "/" || op == "%" || op == "&" || op == "^" || op == "|";

    if (is_arithmetic_operator) {
        return _types.common_arithmetic(lhs, rhs);
    }

    // Comparisons and logical operators.
    return _types.builtin(BuiltinKind::Int);
}

/** The type of `?:` when a branch is a pointer; unknown if neither is. */
const SemType *Checker::pointer_branch_type(const SemType *a, const SemType *b) {
    auto null_like = [](const SemType *type) {
        return type->kind == SemKind::Nullptr || is_integer(type) || is_unknown(type);
    };

    if (is_pointer(a) && is_pointer(b)) {
        if (is_void(b->base) && !is_void(a->base)) {
            return b;
        }

        return a;
    }

    if (is_pointer(a) && null_like(b)) {
        return a;
    }

    if (is_pointer(b) && null_like(a)) {
        return b;
    }

    return _types.unknown();
}

/** The type of `cond ? lhs : rhs`. */
const SemType *Checker::conditional_type(Expr *expr) {
    check_expr(expr->cond);

    const SemType *a = _types.decayed(check_expr(expr->lhs));
    const SemType *b = _types.decayed(check_expr(expr->rhs));

    if (same_type(a, b)) {
        return a;
    }

    if (is_arithmetic(a) && is_arithmetic(b)) {
        return _types.common_arithmetic(a, b);
    }

    return pointer_branch_type(a, b);
}

/** The type of `lhs, rhs`; the left value is thrown away, so it is checked for ignored results. */
const SemType *Checker::comma_type(Expr *expr) {
    check_expr(expr->lhs);
    warn_if_discarded(expr->lhs);

    return check_expr(expr->rhs);
}

/** The return type of a call: a method call, `Tr::m(p)`, or a call through a function or pointer to function. */
const SemType *Checker::call_type(Expr *expr) {
    const Expr *callee = expr->lhs;

    if (callee->kind == ExprKind::Member) {
        return member_call_type(expr);
    }

    if (callee->kind == ExprKind::Name && callee->name.sym != nullptr && callee->name.sym->kind == SymbolKind::Trait) {
        return trait_call_type(expr);
    }

    const SemType *callee_type = check_expr(expr->lhs);

    for (Expr *arg : expr->args) {
        check_expr(arg);
    }

    return function_result(callee_type);
}

/** The result type of calling something of type `callee`: a function or pointer to function; unknown otherwise. */
const SemType *Checker::function_result(const SemType *callee) {
    const SemType *pointer = _types.decayed(callee);

    if (is_pointer(pointer) && pointer->base->kind == SemKind::Function) {
        return pointer->base->base;
    }

    return _types.unknown();
}

/** The element type of `a[i]` (or `i[a]`) when one operand is a pointer or array. */
const SemType *Checker::index_type(Expr *expr) {
    const SemType *lhs = _types.decayed(check_expr(expr->lhs));
    const SemType *rhs = _types.decayed(check_expr(expr->rhs));

    if (is_pointer(lhs)) {
        return lhs->base;
    }

    return is_pointer(rhs) ? rhs->base : _types.unknown();
}

/**
 * The type `.m` or `->m` looks into: the pointee for `->`, or for `.` what is left after stripping all pointer levels
 * (counted in `expr->auto_derefs`). Null if `->` has a non-pointer operand.
 */
const SemType *Checker::member_target(Expr *expr, const SemType *object) {
    if (expr->op != ".") {
        const SemType *pointer = _types.decayed(object);

        // `->` on a non-pointer: the C compiler reports it.
        return is_pointer(pointer) ? pointer->base : nullptr;
    }

    const SemType *target = object;

    while (target->kind == SemKind::Pointer) {
        target = target->base;
        expr->auto_derefs++;
    }

    return target;
}

/**
 * Check the operand of `.m` or `->m` and look `m` up in the record it reaches, recording auto-deref for `.` (spec 4.1)
 * and reporting a missing or ambiguous member. Incomplete when there is nothing to look into.
 */
MemberLookup Checker::find_member(Expr *member) {
    const SemType *object = check_expr(member->lhs);
    const SemType *target = member_target(member, object);
    MemberLookup incomplete{.outcome = MemberLookup::Outcome::Incomplete};

    if (target == nullptr || is_unknown(target)) {
        return incomplete;
    }

    if (!is_record(target)) {
        // `->` to a non-record: the C compiler reports it.
        if (member->op == ".") {
            error(member->member.loc, "'." + member->member.name + "' needs a struct or union, but the operand has "
                                      "type '" + describe_type(object) + "' (spec 4.1)");
        }

        return incomplete;
    }

    MemberLookup found = lookup_member(*target->tag, member->member.name);
    report_member_lookup(member, target, found);

    return found;
}

/** Report a member lookup that found no member, or several trait functions (spec 3.4 step 4). */
void Checker::report_member_lookup(const Expr *member, const SemType *target, const MemberLookup &found) {
    const std::string &name = member->member.name;
    std::string record = describe_type(target);

    if (found.outcome == MemberLookup::Outcome::NotFound) {
        std::string hint = found.function != nullptr ? out_of_scope_hint(name, *found.function->impl->module) : "";
        error(member->member.loc, "'" + record + "' has no member named '" + name + "'" + hint);
    } else if (found.outcome == MemberLookup::Outcome::Ambiguous) {
        std::string traits;
        std::string calls;

        for (const Symbol *candidate : found.candidates) {
            const std::string &trait = candidate->impl->trait->name;
            traits += (traits.empty() ? "" : ", ") + trait;
            calls += (calls.empty() ? "" : " or ") + ("'" + trait + "::" + name + "(p)'");
        }

        error(member->member.loc, "'" + name + "' is defined by more than one trait implemented by '" + record + "' (" +
                                      traits + "); call it as " + calls + " (spec 3.4)");
    }
}

/** The type of `.m` or `->m` used as a value: a field's type (spec 4.1); a method must be called (spec 3.4). */
const SemType *Checker::member_type(Expr *expr) {
    MemberLookup found = find_member(expr);

    if (found.outcome == MemberLookup::Outcome::Field) {
        return found.field->type;
    }

    if (found.outcome == MemberLookup::Outcome::Method) {
        const Symbol &function = *found.function;
        error(expr->member.loc, "'" + function.name + "' is a method of 'struct " + function.impl->type->name +
                                    "'; call it, as in 'x." + function.name + "()' (spec 3.4)");
    }

    return _types.unknown();
}

/** The type of a cast or compound literal: the written type. */
const SemType *Checker::cast_type(Expr *expr) {
    check_type_exprs(expr->type);
    check_expr(expr->lhs);
    check_initializer(expr->init);

    return lower_type(expr->type);
}

/** The type of `_Generic`: the common type of its associations, else unknown. */
const SemType *Checker::generic_type(Expr *expr) {
    check_expr(expr->lhs);

    const SemType *result = nullptr;
    bool all_same = true;

    for (GenericAssoc &assoc : expr->assocs) {
        check_type_exprs(assoc.type);

        const SemType *type = check_expr(assoc.expr);

        if (result == nullptr) {
            result = type;
        } else {
            all_same = all_same && same_type(result, type);
        }
    }

    return result != nullptr && all_same ? result : _types.unknown();
}

} // namespace cove
