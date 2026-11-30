// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "sema/check_internal.h"
#include "support/diag.h"

// Multiple return values: where a call that returns several values may appear (spec 6.4), `return` in a function with
// a return type list (spec 6.2), and destructuring (spec 6.3).

namespace cove {

namespace {

/** A call as diagnostics name it: `'name()'`, or `the call` when the callee has no name. */
std::string call_description(const Ident &callee) {
    return callee.name.empty() ? "the call" : "'" + callee.name + "()'";
}

} // namespace

/** Check the first clause of a `for`, where no multi-value call is allowed (spec 6.3, 6.4). */
void Checker::check_for_init(Stmt *init) {
    if (init == nullptr || init->kind != StmtKind::Expr) {
        check_stmt(init);

        return;
    }

    check_expr(init->expr);
    warn_if_discarded(init->expr);
}

/** Check a statement's own expression, allowing the one multi-value call the statement may hold (spec 6.4). */
void Checker::check_statement_expr(Stmt *stmt) {
    const SemType *results = function_results();

    if (stmt->kind == StmtKind::Return && results != nullptr) {
        check_results_return(stmt, results);

        return;
    }

    if (stmt->kind == StmtKind::Destructure) {
        check_destructuring_declaration(stmt);

        return;
    }

    if (stmt->kind == StmtKind::Expr && check_destructuring_assignment(stmt)) {
        return;
    }

    const SemType *type =
        check_expr_allowing(stmt->expr, stmt->kind == StmtKind::Expr ? discarded_call(stmt->expr) : nullptr);

    if (stmt->kind == StmtKind::Return) {
        convert_literal_to_str(stmt->expr, function_return());
    }

    check_type_parameter_use(stmt, type);
}

/** Report a type parameter used as a condition, or a returned value that is not converted to the result (spec 8.4). */
void Checker::check_type_parameter_use(const Stmt *stmt, const SemType *type) {
    bool is_condition = stmt->kind == StmtKind::If || stmt->kind == StmtKind::While ||
                        stmt->kind == StmtKind::DoWhile || stmt->kind == StmtKind::For ||
                        stmt->kind == StmtKind::Switch;

    if (is_condition && stmt->expr != nullptr) {
        reject_type_parameter(type, nullptr, stmt->expr->loc, "a condition");
    }

    const SemType *result = function_return();

    if (stmt->kind == StmtKind::Return && stmt->expr != nullptr && result != nullptr) {
        check_type_parameter_conversion(result, type, stmt->expr->loc);
    }
}

/** Check `expr`, allowing `call` to return several values (spec 6.4). */
const SemType *Checker::check_expr_allowing(Expr *expr, const Expr *call) {
    _multi_value_call = call;
    const SemType *type = check_expr(expr);
    _multi_value_call = nullptr;

    return type;
}

/** The call an expression statement `call;` or `(void)call;` consists of, parentheses stripped; else null. */
Expr *Checker::discarded_call(Expr *expr) {
    if (expr == nullptr) {
        return nullptr;
    }

    expr = strip_parens(expr);

    if (expr->kind == ExprKind::Cast && is_void(lower_type(expr->type))) {
        expr = strip_parens(expr->lhs);
    }

    return expr->kind == ExprKind::Call ? expr : nullptr;
}

/** The return type of the function being checked; null outside a function. */
const SemType *Checker::function_return() {
    const SemType *type = _function != nullptr ? decl_type(_function) : nullptr;

    return type != nullptr && type->kind == SemKind::Function ? type->base : nullptr;
}

/** The result of the function being checked if it has a return type list (spec 6.2); else null. */
const SemType *Checker::function_results() {
    const SemType *base = function_return();

    return base != nullptr && base->kind == SemKind::Results ? base : nullptr;
}

/**
 * Check `return a, b;` or `return g();` in a function with a return type list (spec 6.2), and spec 8.4's conversion
 * rule.
 */
void Checker::check_results_return(Stmt *stmt, const SemType *results) {
    stmt->results_function = _function;
    Expr *call = stmt->expr != nullptr ? strip_parens(stmt->expr) : nullptr;

    if (call != nullptr && call->kind == ExprKind::Call) {
        const SemType *type = check_expr_allowing(stmt->expr, call);

        if (type->kind == SemKind::Results) {
            if (!results_match(results, type)) {
                Ident callee = callee_ident(call);
                error(callee.loc, "'" + _function->name.name + "' returns '" + describe_type(results) + "', but " +
                                      call_description(callee) + " returns '" + describe_type(type) + "' (spec 6.2)");
            }

            return;
        }
    }

    std::vector<Expr *> values = stmt->expr != nullptr ? comma_operands(stmt->expr) : std::vector<Expr *>{};

    // Each value on its own: checking the Comma node would warn that its left operand is unused.
    for (size_t i = 0; i < values.size(); i++) {
        const SemType *value = check_expr(values[i]);

        if (i < results->results.size()) {
            convert_literal_to_str(values[i], results->results[i]);
            check_type_parameter_conversion(results->results[i], value, values[i]->loc);
        }
    }

    if (values.size() != results->results.size()) {
        error(stmt->loc, "'" + _function->name.name + "' returns " + std::to_string(results->results.size()) +
                             " values, but this return gives " + std::to_string(values.size()) + " (spec 6.2)");
    }
}

/**
 * Check `int n, Error e = f();`: its value is a call with as many values as elements (spec 6.3), and spec 8.4's
 * conversion rule.
 */
void Checker::check_destructuring_declaration(Stmt *stmt) {
    Expr *call = strip_parens(stmt->expr);
    int misplaced_before = _misplaced_calls;
    const SemType *type = check_expr_allowing(stmt->expr, call->kind == ExprKind::Call ? call : nullptr);

    // A misplaced multi-value call inside the value was already reported; a second error would repeat it.
    if (_misplaced_calls != misplaced_before) {
        return;
    }

    if (call->kind != ExprKind::Call || type->kind != SemKind::Results) {
        error(stmt->expr->loc, "a destructuring declaration needs a call to a function with a return type list "
                               "(spec 6.3)");

        return;
    }

    check_destructured_count(call, type, stmt->elements.size());

    for (size_t i = 0; i < stmt->elements.size() && i < type->results.size(); i++) {
        if (stmt->elements[i] != nullptr) {
            const Decl *element = stmt->elements[i]->decls.front();
            check_type_parameter_conversion(decl_type(element), type->results[i], element->name.loc);
        }
    }
}

/**
 * Check `a, b = f();` as a destructuring assignment if `f()` returns several values (spec 6.3), marking the statement,
 * and spec 8.4's conversion rule.
 *
 * @returns false if the statement is not one; it is then checked as plain C.
 */
bool Checker::check_destructuring_assignment(Stmt *stmt) {
    std::vector<Expr *> targets = comma_operands(stmt->expr);
    Expr *assign = targets.back();

    if (targets.size() < 2 || assign->kind != ExprKind::Assign || assign->op != "=") {
        return false;
    }

    Expr *call = strip_parens(assign->rhs);

    if (call->kind != ExprKind::Call || check_expr_allowing(assign->rhs, call)->kind != SemKind::Results) {
        return false;
    }

    targets.back() = assign->lhs;

    const std::vector<const SemType *> &results = assign->rhs->sem->results;

    // A `_` target names nothing, so name resolution's finding for it goes (spec 2.4, 6.3).
    std::vector<NameFinding> &findings = _program.modules[static_cast<size_t>(_module->index)]->name_findings;

    for (size_t i = 0; i < targets.size(); i++) {
        const NamePath *discarded = is_discard(targets[i]) ? &targets[i]->name : nullptr;
        std::erase_if(findings, [&](const NameFinding &found) { return discarded != nullptr && found.path == discarded; });

        if (discarded == nullptr) {
            const SemType *target = check_expr(targets[i]);
            reject_lane_group_operation(targets[i], "=");    // lanes read into a new vector are no target (7.11)

            if (i < results.size()) {
                check_type_parameter_conversion(target, results[i], targets[i]->loc);
            }
        }
    }

    check_destructured_count(call, assign->rhs->sem, targets.size());
    stmt->destructures = true;

    return true;
}

/** Report a destructuring whose number of elements or targets differs from the call's number of values (spec 6.3). */
void Checker::check_destructured_count(const Expr *call, const SemType *results, size_t count) {
    if (count == results->results.size()) {
        return;
    }

    Ident callee = callee_ident(call);
    error(callee.loc, call_description(callee) + " returns " + std::to_string(results->results.size()) +
                          " values, but " + std::to_string(count) + " are destructured (spec 6.3)");
}

/** `result`, or unknown after an error when `call` returns several values where that is not allowed (spec 6.4). */
const SemType *Checker::multi_value_result(const Expr *call, const SemType *result) {
    if (result->kind != SemKind::Results || call == _multi_value_call) {
        return result;
    }

    Ident callee = callee_ident(call);
    _misplaced_calls++;
    error(callee.loc, call_description(callee) + " returns " + std::to_string(result->results.size()) +
                          " values, so it can only be destructured, returned by a function with the same return "
                          "types, or called as a statement (spec 6.4)");

    return _types.unknown();
}

/** The callee as diagnostics show it: `m` of `x.m()`, the name of `f()` as written, or no name for anything else. */
Ident Checker::callee_ident(const Expr *call) {
    const Expr *callee = strip_parens(call->lhs);

    if (callee->kind == ExprKind::Member) {
        return callee->member;
    }

    if (callee->kind == ExprKind::Name) {
        return Ident{callee->name.spelling(), callee->loc};
    }

    return Ident{"", call->loc};
}

} // namespace cove
