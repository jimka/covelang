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
    if (init == nullptr || init->kind != StmtKind::Expr || init->rare->macro_answer != nullptr) {
        check_stmt(init);

        return;
    }

    check_expr(init->expr);
    warn_if_discarded(init->expr);
}

/**
 * If the checked `stmt` is `_ = f();`, record it on the finding of its `_` (spec 6.3), unless `f` is known to return
 * nothing or is a macro, whose expansion a cast could split.
 */
void Checker::note_discard(const Stmt &stmt) {
    const Expr *expr = stmt.kind == StmtKind::Expr && stmt.expr->kind == ExprKind::Assign ? stmt.expr : nullptr;
    const Expr *call = expr != nullptr && expr->op == "=" && is_discard(expr->lhs) ? strip_parens(expr->rhs) : nullptr;
    bool drops = call != nullptr && call->kind == ExprKind::Call && !is_void(call->sem);
    const CName *c_name = drops ? call->called->callee.c_name : nullptr;

    if (drops && (c_name == nullptr || c_name->kind != CKind::Macro)) {
        for (NameFinding &found : _program.modules[static_cast<size_t>(_at.module->index)]->name_findings) {
            found.discards = found.path == &expr->lhs->name ? expr : found.discards;
        }
    }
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

    check_expr_allowing(stmt->expr, stmt->kind == StmtKind::Expr ? discarded_call(stmt->expr) : nullptr);
    note_discard(*stmt);

    if (stmt->kind == StmtKind::Return && stmt->expr != nullptr && function_return() != nullptr) {
        convert_value(stmt->expr, function_return(), stmt->expr->loc);
        reject_dangling_slice(stmt->expr);
    }

    bool is_condition = stmt->kind == StmtKind::If || stmt->kind == StmtKind::While ||
                        stmt->kind == StmtKind::DoWhile || stmt->kind == StmtKind::For ||
                        stmt->kind == StmtKind::Switch;

    if (is_condition && stmt->expr != nullptr) {
        check_condition(stmt->expr, stmt->kind == StmtKind::Switch ? "switch" : "a condition");
    }
}

/** Check `condition`, of a statement or `?:` as `op` names it, which no type parameter may be (spec 7.1, 8.4). */
void Checker::check_condition(Expr *condition, const std::string &op) {
    const SemType *type = check_expr(condition);

    if (!reject_type_parameter(type, nullptr, condition->loc, "a condition")) {
        operands_type(OperatorForm::Condition, op, condition, nullptr, condition->loc);
    }
}

/** Check `expr`, allowing `call` to return several values (spec 6.4). */
const SemType *Checker::check_expr_allowing(Expr *expr, const Expr *call) {
    Scoped allowed(_at.multi_value_call, call);

    return check_expr(expr);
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
    const SemType *type = _at.function != nullptr ? decl_type(_at.function) : nullptr;

    return type != nullptr && type->kind == SemKind::Function ? type->base : nullptr;
}

/** The result of the function being checked if it has a return type list (spec 6.2); else null. */
const SemType *Checker::function_results() {
    const SemType *base = function_return();

    return base != nullptr && base->kind == SemKind::Results ? base : nullptr;
}

/**
 * Check `return a, b;` or `return g();` in a function with a return type list (spec 6.2), and check_conversion.
 */
void Checker::check_results_return(Stmt *stmt, const SemType *results) {
    stmt->rare.edit().results_function = _at.function;
    Expr *call = stmt->expr != nullptr ? strip_parens(stmt->expr) : nullptr;

    if (call != nullptr && call->kind == ExprKind::Call) {
        const SemType *type = check_expr_allowing(stmt->expr, call);

        if (type->kind == SemKind::Results || after_error(type)) {
            if (type->kind == SemKind::Results && !matches_trait_type(results, type)) {
                Ident callee = callee_ident(call);
                error(callee.loc, "'" + _at.function->name.name + "' returns '" + describe_type(results) + "', but " +
                                      call_description(callee) + " returns '" + describe_type(type) + "' (spec 6.2)");
            }

            return;
        }
    }

    std::vector<Expr *> values = stmt->expr != nullptr ? comma_operands(stmt->expr) : std::vector<Expr *>{};

    // Each value on its own: checking the Comma node would warn that its left operand is unused.
    for (size_t i = 0; i < values.size(); i++) {
        check_expr(values[i]);

        if (i < results->results.size()) {
            convert_value(values[i], results->results[i], values[i]->loc);
            reject_dangling_slice(values[i]);
        }
    }

    if (values.size() != results->results.size()) {
        error(stmt->loc, "'" + _at.function->name.name + "' returns " + std::to_string(results->results.size()) +
                             " values, but this return gives " + std::to_string(values.size()) + " (spec 6.2)");
    }
}

/**
 * Check `int n, Error e = f();`: its value is a call with as many values as elements (spec 6.3), and
 * convert_destructured.
 */
void Checker::check_destructuring_declaration(Stmt *stmt) {
    Expr *call = strip_parens(stmt->expr);
    int misplaced_before = _at.misplaced_calls;

    // Before the call, so that the fix that creates its function knows them.
    for (DeclGroup *element : stmt->elements) {
        if (element != nullptr) {
            element->decl->sem = decl_type(element->decl);
        }
    }

    const SemType *type = check_expr_allowing(stmt->expr, call->kind == ExprKind::Call ? call : nullptr);

    // A misplaced multi-value call or another error inside the value was already reported; a second would repeat it.
    if (_at.misplaced_calls != misplaced_before || after_error(type)) {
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
            const Decl *element = stmt->elements[i]->decl;
            convert_destructured(element->sem, type->results[i], element->name.loc);
        }
    }
}

/**
 * Check `a, b = f();` as a destructuring assignment if `f()` returns several values (spec 6.3), marking the statement,
 * and convert_destructured.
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
    const SemType *type = call->kind == ExprKind::Call ? check_expr_allowing(assign->rhs, call) : nullptr;

    if (type == nullptr || (type->kind != SemKind::Results && !after_error(type))) {
        return false;
    }

    targets.back() = assign->lhs;

    const std::vector<const SemType *> &results = type->results;

    // A `_` target names nothing, so name resolution's finding for it goes (spec 2.4, 6.3).
    std::vector<NameFinding> &findings = _program.modules[static_cast<size_t>(_at.module->index)]->name_findings;

    for (size_t i = 0; i < targets.size(); i++) {
        const NamePath *discarded = is_discard(targets[i]) ? &targets[i]->name : nullptr;
        std::erase_if(findings, [&](const NameFinding &found) { return discarded != nullptr && found.path == discarded; });

        if (discarded == nullptr) {
            const SemType *target = check_expr(targets[i]);

            // Lanes read into a new vector are no target (spec 7.11).
            if (!reject_lane_group_operation(targets[i], "=")) {
                check_written(targets[i], "=", "C23 6.5.17.1", targets[i]->loc);
            }

            if (i < results.size()) {
                convert_destructured(target, results[i], targets[i]->loc);
            }
        }
    }

    check_destructured_count(call, type, targets.size());
    stmt->destructures = true;

    return true;
}

/**
 * check_conversion of a destructured value of type `value` to `target` at `loc`, which a slice passes for a slice of
 * its element type with qualifiers added, as the emitter reads it through a union; note_slice_type's note for a slice
 * target (spec 7.14).
 */
void Checker::convert_destructured(const SemType *target, const SemType *value, const Loc &loc) {
    if (!adds_qualifiers(slice_element(value), slice_element(target)) && check_conversion(target, value, loc) &&
        slice_element(target) != nullptr) {
        note_slice_type(value, slice_element(target), loc);
    }
}

/** Report a destructuring whose number of elements or targets differs from the call's number of values (spec 6.3). */
void Checker::check_destructured_count(const Expr *call, const SemType *results, size_t count) {
    if (after_error(results) || count == results->results.size()) {
        return;
    }

    Ident callee = callee_ident(call);
    error(callee.loc, call_description(callee) + " returns " + std::to_string(results->results.size()) +
                          " values, but " + std::to_string(count) + " are destructured (spec 6.3)");
}

/** `result`, or unknown after an error when `call` returns several values where that is not allowed (spec 6.4). */
const SemType *Checker::multi_value_result(const Expr *call, const SemType *result) {
    if (result->kind != SemKind::Results || call == _at.multi_value_call) {
        return result;
    }

    Ident callee = callee_ident(call);
    _at.misplaced_calls++;
    error(callee.loc, call_description(callee) + " returns " + std::to_string(result->results.size()) +
                          " values, so it can only be destructured, returned by a function with the same return "
                          "types, or called as a statement (spec 6.4)");

    return _types.unknown();
}

Ident callee_ident(const Expr *call) {
    if (call->kind == ExprKind::Binary) {
        const Callee &called = call->called->callee;

        return Ident{called.trait()->name + "::" + called.declaration->name.name, call->loc};
    }

    const Expr *callee = strip_parens(call->lhs);

    if (callee->kind == ExprKind::Member) {
        return callee->access->member;
    }

    if (callee->kind == ExprKind::Name) {
        return Ident{callee->name.spelling(), callee->loc};
    }

    return Ident{"", call->loc};
}

/** Report a returned slice of, or `pointer` into, an automatic array, through `()`, `?:` and std::slice's methods. */
void Checker::reject_dangling_slice(const Expr *value, bool pointer) {
    value = strip_parens(value);
    const Symbol *method = value->called->callee.function();
    const SemType *before = value->rare->converted_from;

    if (value->kind == ExprKind::Conditional) {
        reject_dangling_slice(value->lhs, pointer);
        reject_dangling_slice(value->rhs, pointer);
    } else if (value->kind == ExprKind::Call && method != nullptr && value->lhs->kind == ExprKind::Member &&
               method->module->name == "std::slice") {
        reject_dangling_slice(value->lhs->lhs, pointer || value->sem->kind == SemKind::Pointer);  // `buf[a:b].at(0)`
    } else if (before != nullptr && before->kind == SemKind::Array && is_automatic(value)) {
        error(value->loc, std::string(pointer ? "the pointer would outlive the array it points into"
                                              : "the slice would outlive the array it views") +
                              ", which ends when the function returns (spec 7.14)");
    }
}

/** True if the array `expr` has automatic storage duration, or is a member or element of an object that has it. */
bool Checker::is_automatic(const Expr *expr) const {
    expr = strip_parens(expr);
    bool in_array = expr->kind == ExprKind::Index && expr->lhs->sem->kind == SemKind::Array;
    const Decl *local = expr->kind == ExprKind::Name ? expr->name.to.decl() : nullptr;

    // `*&a` is `a`.
    const Expr *address = expr->kind == ExprKind::Unary && expr->op == "*" ? strip_parens(expr->lhs) : nullptr;

    if ((expr->kind == ExprKind::Member && expr->op == "." && expr->auto_derefs == 0) || in_array) {
        return is_automatic(expr->lhs);
    }

    if (address != nullptr && address->kind == ExprKind::Unary && address->op == "&") {
        return is_automatic(address->lhs);
    }

    uint8_t lasting = STORAGE_STATIC | STORAGE_EXTERN | STORAGE_THREAD_LOCAL;

    return (local != nullptr && (local->group->storage & lasting) == 0) || expr->name.to.param() != nullptr ||
           (expr->kind == ExprKind::CompoundLiteral && _at.function != nullptr);
}

} // namespace cove
