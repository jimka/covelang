#include "sema/check.h"

#include "sema/check_internal.h"
#include "support/diag.h"

namespace cove {

/** Create a checker that allocates types in `types` and finds impl functions in `impls`. */
Checker::Checker(TypeTable &types, const ImplTable &impls) : _types(types), _impls(impls) {}

/** Check every top-level group of the module, including the items of impl and trait blocks. */
void Checker::check_module(Module &module) {
    _module = &module;

    for (DeclGroup *group : module.ast.items) {
        if (group->kind == GroupKind::Impl) {
            for (DeclGroup *item : group->impl->items) {
                check_definitions(item);
            }
        } else if (group->kind == GroupKind::Trait) {
            for (DeclGroup *item : group->trait->items) {
                check_group(item);
            }
        } else {
            check_definitions(group);
        }
    }
}

/** Check one top-level group, then the body of each function it defines. */
void Checker::check_definitions(DeclGroup *group) {
    check_group(group);

    for (Decl *decl : group->decls) {
        if (decl->body != nullptr) {
            _function = decl;
            check_stmt(decl->body);
            _function = nullptr;
        }
    }
}

// ---- traversal

/** Check the expressions of one declaration group: specifiers, declarators and initializers. */
void Checker::check_group(DeclGroup *group) {
    if (group->kind == GroupKind::StaticAssert) {
        check_expr(group->assert_cond);

        return;
    }

    if (group->kind == GroupKind::Directive) {
        return;
    }

    check_base_exprs(group->base);
    check_type_exprs(group->align_type);
    check_expr(group->align_expr);

    for (Decl *decl : group->decls) {
        check_derived_exprs(decl->type);
        check_expr(decl->bit_width);
        check_initializer(decl->init, decl->init != nullptr ? decl_type(decl) : nullptr);
    }
}

/** Check the expressions inside a complete type: derived layers, then the base. */
void Checker::check_type_exprs(Type *type) {
    if (type == nullptr) {
        return;
    }

    check_derived_exprs(type);

    while (is_derived(type->kind)) {
        type = type->base;
    }

    check_base_exprs(type);
}

/** Check the expressions inside the layers a declarator added: array sizes and parameter types. */
void Checker::check_derived_exprs(Type *type) {
    while (type != nullptr && is_derived(type->kind)) {
        if (type->kind == TypeKind::Array) {
            check_expr(type->array_size);
        } else if (type->kind == TypeKind::Function) {
            for (Param &param : type->params) {
                check_type_exprs(param.type);
            }
        }

        type = type->base;
    }
}

/** Check the expressions inside a base type: `_BitInt` widths, `typeof` operands, tag bodies. */
void Checker::check_base_exprs(Type *type) {
    if (type == nullptr) {
        return;
    }

    switch (type->kind) {
    case TypeKind::Builtin:
        check_expr(type->bitint_width);
        break;
    case TypeKind::Tag:
        check_tag(type->tag);
        break;
    case TypeKind::Typeof:
        check_expr(type->typeof_expr);
        check_type_exprs(type->typeof_type);
        break;
    case TypeKind::AtomicSpecifier:
        check_type_exprs(type->base);
        break;
    case TypeKind::Results:
        for (Type *element : type->results) {
            check_type_exprs(element);
        }

        break;
    case TypeKind::Named:
    case TypeKind::Inferred:
    case TypeKind::Pointer:
    case TypeKind::Array:
    case TypeKind::Function:
        break;
    }
}

/** Check the member groups and enumerator values of a tag. */
void Checker::check_tag(TagDecl *tag) {
    for (DeclGroup *member : tag->members) {
        check_group(member);
    }

    for (Enumerator &enumerator : tag->enumerators) {
        check_expr(enumerator.value);
    }

    check_composed_fields(*tag);
}

/**
 * Check an initializer expression, or a brace list item by item.
 *
 * @param init the initializer, or null
 * @param target the type the initializer initializes, or null when unknown
 */
void Checker::check_initializer(Initializer *init, const SemType *target) {
    if (init == nullptr) {
        return;
    }

    check_expr(init->expr);

    if (init->is_list) {
        check_initializer_list(*init, target);
    }
}

/** Check one statement and its children, then warn about ignored results (spec 6). */
void Checker::check_stmt(Stmt *stmt) {
    if (stmt == nullptr) {
        return;
    }

    if (stmt->decl != nullptr) {
        check_group(stmt->decl);
    }

    check_for_init(stmt->init);
    check_statement_expr(stmt);
    check_expr(stmt->inc);

    if (stmt->kind == StmtKind::Expr) {
        warn_if_discarded(stmt->expr);
    } else if (stmt->kind == StmtKind::For) {
        warn_if_discarded(stmt->inc);
    }

    for (DeclGroup *element : stmt->elements) {
        if (element != nullptr) {
            check_group(element);
        }
    }

    for (Stmt *item : stmt->items) {
        check_stmt(item);
    }

    check_stmt(stmt->body);
    check_stmt(stmt->else_body);
}

// ---- must-use (spec 6)

/** Warn about calls whose value `expr` throws away, looking through parentheses, commas and `?:` (spec 6). */
void Checker::warn_if_discarded(const Expr *expr) {
    if (expr == nullptr) {
        return;
    }

    switch (expr->kind) {
    case ExprKind::Paren:
        warn_if_discarded(expr->lhs);
        break;
    case ExprKind::Comma:
        // The left operand was handled when the comma was checked.
        warn_if_discarded(expr->rhs);
        break;
    case ExprKind::Conditional:
        warn_if_discarded(expr->lhs);
        warn_if_discarded(expr->rhs);
        break;
    case ExprKind::Call:
        warn_unused_result(expr);
        break;
    case ExprKind::Name:
    case ExprKind::IntLiteral:
    case ExprKind::FloatLiteral:
    case ExprKind::CharLiteral:
    case ExprKind::StringLiteral:
    case ExprKind::BoolLiteral:
    case ExprKind::NullptrLiteral:
    case ExprKind::Unary:
    case ExprKind::PostIncDec:
    case ExprKind::Binary:
    case ExprKind::Assign:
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
}

/** Warn if `call` calls a Cove function that returns a value and is not `[[discardable]]` (spec 6). */
void Checker::warn_unused_result(const Expr *call) {
    const Symbol *function = called_function(call);

    if (function == nullptr) {
        return;
    }

    const SemType *type = decl_type(function->decl);
    bool returns_value = type->kind == SemKind::Function && !is_void(type->base);

    // A multi-value call outside the positions spec 6.4 allows was already reported as an error.
    bool misplaced = returns_value && type->base->kind == SemKind::Results && call->sem->kind != SemKind::Results;

    if (!returns_value || misplaced || is_discardable(*function)) {
        return;
    }

    Ident callee = callee_ident(call);
    warning(callee.loc, "result of '" + callee.name + "()' is unused; cast it to (void) to discard it (spec 6)");
}

/**
 * The Cove function `call` calls: the impl function the type checker recorded for `x.m()` and `Tr::m(p)`, else the
 * function a parenthesis-stripped name callee is bound to (`f()`, `T::f()`); null for anything else.
 */
const Symbol *Checker::called_function(const Expr *call) {
    if (call->method != nullptr) {
        return call->method;
    }

    const Expr *callee = strip_parens(call->lhs);
    bool names_function = callee->kind == ExprKind::Name && callee->name.sym != nullptr &&
                          callee->name.sym->kind == SymbolKind::Function;

    return names_function ? callee->name.sym : nullptr;
}

/** True if the function's declaration or definition carries `[[discardable]]`, on the group or the declarator. */
bool Checker::is_discardable(const Symbol &function) {
    for (const Decl *decl : {function.decl, function.definition}) {
        if (decl == nullptr) {
            continue;
        }

        bool on_declarator = find_attribute(decl->attrs, "discardable") != nullptr;
        bool on_group = decl->group != nullptr && find_attribute(decl->group->attrs, "discardable") != nullptr;

        if (on_declarator || on_group) {
            return true;
        }
    }

    return false;
}

/**
 * Type-check every module of the program, filling in Expr::sem and Expr::auto_derefs.
 *
 * @param program - the program to check.
 * @returns false if any error was reported.
 */
bool check_types(Program &program) {
    int errors_before = error_count();
    Checker checker(program.types, program.impls);
    checker.check_impls();

    for (const auto &module : program.modules) {
        checker.check_module(*module);
    }

    return error_count() == errors_before;
}

} // namespace cove
