// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "sema/check.h"

#include <algorithm>
#include <utility>

#include "sema/check_internal.h"
#include "sema/definition_order.h"
#include "sema/fixes.h"
#include "support/diag.h"

namespace cove {

/**
 * Create a checker of `program` that allocates types in its table and finds impl functions in its impls.
 */
Checker::Checker(Program &program)
    : _program(program), _types(program.types), _impls(program.impls) {}

/** Check the constants of the module, each recording what it calls that only the checker finds. */
void Checker::check_constants(Module &module) {
    for (DeclGroup *group : module.ast.items) {
        if (Symbol *constant = defined_constant(*group)) {
            Enter own(*this, place_of(*group));
            _constants.push_back(constant);
            reject_inline_attribute(*group);
            check_group(group);
        }
    }
}

/** The place of `group`, declared at file scope, in an impl or in a trait, whoever asks for it first. */
Checker::Place Checker::place_of(const DeclGroup &group) {
    const Decl *decl = group.decl;

    return {.module = spelling_module(group.loc),
            .constant = defined_constant(group),
            .in_header = decl != nullptr ? header_declaration(*decl) : nullptr,
            .in_initializer = decl != nullptr && decl->type->kind == TypeKind::Inferred};
}

/**
 * Record a call of `function`, an impl function, at `use`, through `.`, `->`, its trait or an operator, which only the
 * checker tells: the constant being checked is then defined in place (place_constants), and a declaration its module's
 * header prints names `function` (emit_declarations); `function` is null where a type parameter's impl decides.
 */
void Checker::note_impl_call(const Ident &use, const Symbol *function) {
    if (_at.constant != nullptr && _at.constant->object_use.name.empty()) {
        _at.constant->object_use = use;
    }

    if (_at.in_header != nullptr && function != nullptr) {
        _at.in_header->sym->declaration_uses.push_back({function, _at.in_initializer});
    }
}

/** Check every top-level group of the module but its constants, including the items of impl and trait blocks. */
void Checker::check_module(Module &module) {
    for (DeclGroup *group : module.ast.items) {
        if (group->kind == GroupKind::Impl) {
            for (DeclGroup *item : group->impl->items) {
                check_definitions(item);
            }
        } else if (group->kind == GroupKind::Trait) {
            for (DeclGroup *item : group->trait->items) {
                Enter own(*this, place_of(*item));
                check_group(item);
            }
        } else {
            check_definitions(group);
        }
    }
}

/** Check one top-level group, then the body of the function it defines. */
void Checker::check_definitions(DeclGroup *group) {
    // A constant's group was checked before every other (check_constants).
    if (defined_constant(*group) == nullptr) {
        Enter own(*this, place_of(*group));
        reject_inline_attribute(*group);
        check_group(group);
    }

    if (Decl *decl = group->decl; decl != nullptr) {
        report_repeated_tag(*decl);

        if (decl->body != nullptr) {
            Enter body(*this, {.module = spelling_module(group->loc), .function = decl});

            if (decl->has_va_param()) {
                va_param_type(decl->type->rare.edit().va_param);
            }

            const SemType *type = decl_type(decl);
            decl->returns_void = type->kind == SemKind::Function && is_void(type->base);

            // A definition's parameters and result are objects of their types (spec 2.4).
            for (Param &param : decl->type->params) {
                report_incomplete(param_type(param), param.name.name.empty() ? param.loc : param.name.loc);
            }

            report_incomplete(type->base, decl->name.loc);
            check_stmt(decl->body);
            check_gotos();

            if (decl->sym != nullptr && decl->sym->is_exported_inline()) {
                check_inline_function(*decl);
            }

            if (!decl->rare->cpu_sets.empty()) {
                check_cpu_function(*decl, type);
            }

            if (decl->sym != nullptr && decl->sym->is_generic()) {
                check_generic_function(*decl);
            }
        }
    }
}

// ---- traversal

/** Check the expressions of one declaration group: specifiers, declarators and initializers. */
void Checker::check_group(DeclGroup *group) {
    if (group->kind == GroupKind::StaticAssert) {
        check_expr(group->assert_cond);
        check_expr(group->assert_message);

        // A copy whose arguments break it is reported at the use (spec 8.4).
        if (_at.function != nullptr) {
            add_copy_need({.loc = group->loc, .assertion = group});
        }

        return;
    }

    if (group->kind == GroupKind::Directive) {
        return;
    }

    check_base_exprs(group->base);
    check_type_exprs(group->align_type);
    check_expr(group->align_expr);

    if (Decl *decl = group->decl; decl != nullptr) {
        if (decl->is_function() && (group->align_type != nullptr || group->align_expr != nullptr)) {
            error(decl->name.loc, "'alignas' cannot apply to a function (C23 6.7.6), and has no Cove form: align an "
                                  "object (spec 7.1)");
        }

        // Only the parameters of a function declared at file scope, in an impl or in a trait may be [[exact]]; of one
        // of them outside a trait and a trait impl have a default, and of such a one that is generic be `inline`.
        bool declares = decl->is_function() && (group->storage & STORAGE_TYPEDEF) == 0 && _at.function == nullptr;
        const Symbol *sym = decl->sym;
        bool plain = declares && sym != nullptr && (sym->impl == nullptr || sym->impl->trait == nullptr);
        bool splits = plain && sym->is_generic();
        check_derived_exprs(decl->type, declares, splits, plain);
        check_type_defaults(decl->type_params, sym != nullptr && sym->impl != nullptr ? impl_function_spelling(*sym)
                                                                                      : decl->name.name);
        check_expr(decl->bit_width);
        // Also reports a vector typedef's problems when nothing uses it (spec 7.11).
        decl->sem = decl_type(decl);
        // An object needs its type complete; any declaration an array of one (spec 2.4).
        bool external = (group->storage & STORAGE_EXTERN) != 0 && decl->init == nullptr;
        bool object = !decl->is_function() && (group->storage & STORAGE_TYPEDEF) == 0 && !external;
        report_incomplete(decl->sem, decl->name.loc, object);

        Scoped header(_at.in_header, initializer_header(*group));  // spec 7.9
        Scoped initializer(_at.in_initializer, true);
        Scoped object_values(_at.constexpr_object, (group->storage & STORAGE_CONSTEXPR) != 0 ? group : nullptr);
        check_initializer(decl->init, decl->init != nullptr ? decl->sem : nullptr);
    }
}

/**
 * `decl` when its module's header prints its declaration (spec 7.4, 7.9): a function's or variable's, not generic,
 * that is exported or that a test file names, but a constant its types header defines; else null.
 */
const Decl *Checker::header_declaration(const Decl &decl) {
    const Symbol *sym = decl.sym;
    bool object = sym != nullptr && (sym->kind == SymbolKind::Function || sym->kind == SymbolKind::Variable);

    // Until the constants are placed, the errors one may get wait for its place (note_static_use).
    bool types_header = object && _constants_placed && sym->is_types_header_constant();

    return object && !sym->is_generic() && !types_header && (!sym->is_static || sym->is_reached) ? &decl : nullptr;
}

/**
 * Report a declaration that the generated C prints twice whose type defines a struct, union or enum, at any depth of
 * its declarator: a function's prototype and definition, or a header's declaration of a variable and its definition,
 * since C would read each as a new type, or whose type is inferred, which C gives only a definition (spec 7.4).
 */
void Checker::report_repeated_tag(const Decl &decl) {
    const Symbol *sym = decl.sym;
    bool function = sym != nullptr && sym->kind == SymbolKind::Function && decl.has_body;
    bool declared = sym != nullptr && sym->kind == SymbolKind::Variable && header_declaration(decl) != nullptr;
    const Type *base = innermost(decl.type);

    if (declared && base->kind == TypeKind::Inferred && !sym->is_constexpr_object()) {
        error(decl.name.loc, "'" + decl.name.name + "' is declared twice in the generated C, but its type is inferred " +
                                 "from its initializer, which only its definition has; write the type (spec 7.4)");

        return;
    }

    if ((function || declared) && base->kind == TypeKind::Tag && base->tag->has_body) {
        TagKind kind = base->tag->kind;
        std::string defines = kind == TagKind::Enum ? "an enum" : "a " + std::string(tag_keyword(kind));
        error(decl.name.loc, "'" + decl.name.name + "' is declared twice in the generated C, but its type defines " +
                                 defines + ", which each declaration would define anew; give it a tag or a typedef " +
                                 "(spec 7.4)");
    }
}

/** Check the expressions inside a complete type: derived layers, then the base. */
void Checker::check_type_exprs(Type *type) {
    if (type == nullptr) {
        return;
    }

    check_derived_exprs(type);

    check_base_exprs(innermost(type));
}

/** Check the expressions inside each written type argument, of a type or of a name in an expression (spec 8.6). */
void Checker::check_type_args(const std::vector<Type *> &args) {
    for (Type *arg : args) {
        check_type_exprs(arg);
    }
}

/**
 * Check the expressions inside the layers a declarator added: array sizes, parameter types and defaults. A parameter
 * marked [[exact]] is an error but in the first layer of a function's own declaration, `declares_function` (spec 7.13),
 * as the rule sees only the calls of a declared function; one marked `inline` but there in a generic function whose
 * copies the mark may split, `splits_copies`, and of a pointer-to-function type (spec 8.1); a default but there in a
 * function that `takes_defaults`, without `...` (spec 7.15).
 */
void Checker::check_derived_exprs(Type *type, bool declares_function, bool splits_copies, bool takes_defaults) {
    for (bool own = declares_function; type != nullptr && is_derived(type->kind); type = type->base, own = false) {
        if (type->kind == TypeKind::Array) {
            check_expr(type->array_size);
            check_array_length(*type);
        } else if (type->kind == TypeKind::Function) {
            for (Param &param : type->params) {
                check_type_exprs(param.type);
                const Attribute *exact = own ? nullptr : find_attribute(param.attrs, "exact");

                if (exact != nullptr) {
                    error(exact->loc, "'[[exact]]' marks a parameter of a function declared at file scope, in an "
                                      "impl or in a trait; a function pointer, a typedef or a block-scope declaration "
                                      "takes none (spec 7.13)");
                }

                if (param.is_inline && !(own && splits_copies)) {
                    error(param.inline_loc, "'inline' marks a parameter of a generic function defined at file scope "
                                            "or in an impl, whose copies it splits; a function that is not generic, a "
                                            "trait's or a trait impl's function, a function pointer, a typedef or a "
                                            "block-scope declaration takes none (spec 8.1)");
                } else if (const SemType *passed = param.is_inline ? param_type(param) : nullptr;
                           passed != nullptr && (passed->kind != SemKind::Pointer ||
                                                 passed->base->kind != SemKind::Function)) {
                    error(param.inline_loc, "'inline' marks a parameter whose type is a pointer to a function, so "
                                            "that each function passed gets its own copy (spec 8.1)");
                }

                check_default(param, own && takes_defaults && !type->variadic);
            }
        }
    }
}

/**
 * Check `param`'s default, if it has one, where it is declared (spec 7.15): an error unless `allowed`, else a constant
 * judged as the argument of an [[exact]] parameter (spec 7.13), and for a string literal a `Str` or pointer-to-const
 * parameter. Sets `Param::default_arg`, what a call that leaves the parameter out passes.
 */
void Checker::check_default(Param &param, bool allowed) {
    Expr *value = param.default_value != nullptr ? param.default_value->expr : nullptr;

    if (value == nullptr) {
        return;
    }

    if (!allowed) {
        error(value->loc, "a default is given only to a parameter of a function declared at file scope or in an "
                          "inherent impl, and without '...'; a trait's or trait impl's function, a function pointer, "
                          "a typedef, a type name or a block-scope declaration takes none (spec 7.15)");

        return;
    }

    // Calls print the default's value, never the module's header, so a static it names is no error there.
    Scoped header(_at.in_header, nullptr);
    check_expr(value);

    // A default that names what nothing declares gets that error only (spec 2.4).
    if (holds_undeclared(value)) {
        return;
    }

    const SemType *type = param_type(param);
    convert_to_item(value, type);
    std::string named = "the default" + (param.name.name.empty() ? "" : " of '" + param.name.name + "'");
    param.default_arg = passed_default(value);
    bool readable = is_std_str(type) || (type->kind == SemKind::Pointer && (type->base->quals & QUAL_CONST) != 0);
    ConstantValue::State state = constant_value(value).state;

    // A constant C gives no value gets 7.13's message, which says why.
    if (report_no_value(value, state, named)) {
        return;
    }

    // Any other null is no constant, with the reason Cove cannot tell its type, if it has one.
    if (param.default_arg == nullptr) {
        const SemType *untold =
            state == ConstantValue::State::None ? nullptr : untold_constant_type(strip_parens(value));
        std::string why = untold != nullptr ? " (" + untold->reason + ")" : "";
        error(value->loc, named + " is no constant whose value Cove knows" + why + ": a default is a literal, a string "
                                  "literal without macro names, 'nullptr', or an integer constant expression Cove "
                                  "evaluates (spec 7.13, 7.15)");
    } else if (strip_parens(value)->kind == ExprKind::StringLiteral && !readable) {
        error(value->loc, named + " is a string literal, which a parameter takes only as a 'Str' or a pointer to "
                                  "const, since writing to a literal is undefined (spec 7.15)");
    } else {
        check_exact_argument(value, type, ExactNames{named, "its parameter", "default"});
    }
}

/**
 * What a call that leaves out the parameter whose checked default is `value` passes (spec 7.15): a literal, under
 * parentheses and unary `+` and `-`, `nullptr` or a string literal whose pieces are all string literals, as written;
 * any other integer constant Cove evaluates as an integer literal of its value, which every module's C can spell; null
 * for anything else.
 */
const Expr *Checker::passed_default(Expr *value) {
    const Expr *leaf = strip_parens(value);
    std::string sign;
    const Expr *number = under_signs(value, sign);

    bool names = std::ranges::any_of(leaf->args, [](const Expr *piece) { return piece->kind == ExprKind::Name; });
    bool literal = number->kind == ExprKind::IntLiteral || number->kind == ExprKind::FloatLiteral ||
                   number->kind == ExprKind::CharLiteral || number->kind == ExprKind::BoolLiteral ||
                   leaf->kind == ExprKind::NullptrLiteral || (leaf->kind == ExprKind::StringLiteral && !names);

    if (literal) {
        return value;
    }

    ConstantValue constant = constant_value(value);

    if (constant.state != ConstantValue::State::Known) {
        return nullptr;
    }

    Expr *made = made_expr(ExprKind::IntLiteral, value->loc);
    made->text = const_cast<Ast &>(_at.module->ast).keep_text(c_integer_text(constant.value));

    return made;
}

/** Check the expressions inside a base type: `_BitInt` widths, `typeof` operands, tag bodies, lane counts. */
void Checker::check_base_exprs(Type *type) {
    if (type == nullptr) {
        return;
    }

    // `sizeof(float<5>)` lowers no type, so the lanes are checked here (spec 7.11).
    if (!type->rare->lanes.name.empty()) {
        lower_vector(type);
    }

    switch (type->kind) {
    case TypeKind::Builtin:
        check_expr(type->bitint_width);
        break;
    case TypeKind::Tag:
        check_tag(type->tag);
        break;
    case TypeKind::Typeof:
        check_typeof(*type);
        check_type_exprs(type->rare->typeof_type);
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
        check_type_args(type->name.type_args);

        if (!type->name.type_args.empty()) {
            lower_base(type);
        }

        break;
    case TypeKind::Macro:  // its arguments are C tokens (spec 2.4), but the names it declares need their types
        macro_type(type);
        break;
    case TypeKind::Inferred:
    case TypeKind::Pointer:
    case TypeKind::Array:
    case TypeKind::Function:
        break;
    }
}

/** Check the member groups and enumerator values of a tag. */
void Checker::check_tag(TagDecl *tag) {
    check_type_defaults(tag->type_params, tag->name.spelling());

    for (DeclGroup *member : tag->members) {
        Scoped header(_at.in_header, nullptr);
        check_group(member);
    }

    // The backend finds a generic's fields built, to print each instance's (spec 8.5), and cove check --index every
    // struct's, block-scope ones included, to list its members. This decides a body's enum, before its values are read.
    if (tag->has_body) {
        fields_of(*lower_tag(tag)->tag);
    }

    for (Enumerator &enumerator : tag->enumerators) {
        check_expr(enumerator.value);
    }

    // A fixed underlying type holds every value of its enum (C23 6.7.3.3).
    const SemType *underlying = tag->has_body && tag->enum_base != nullptr ? lower_tag(tag)->tag->underlying : nullptr;
    const SemType *fixed = underlying != nullptr && is_integer(underlying) ? underlying : nullptr;
    const std::vector<EnumeratorValue> *values = fixed != nullptr ? &enum_values(*tag) : nullptr;

    for (size_t i = 0; values != nullptr && i < values->size(); i++) {
        const ConstantValue &value = (*values)[i].value;
        const Ident &name = tag->enumerators[i].name;

        if (value.state == ConstantValue::State::Known && !holds_integer(fixed, value.value)) {
            error(name.loc, "enumerator '" + name.name + "' has the value " + decimal_text(value.value) +
                                ", which the fixed underlying type '" + describe_type(fixed) +
                                "' of its enum does not hold (C23 6.7.3.3)");
        }
    }

    check_composed_fields(*tag);
}

/** True if `expr`, checked, holds the address of a variable, string or function, never null; `object`: if it is one. */
static bool holds_address(const Expr *expr, bool object) {
    expr = strip_parens(expr);
    bool address = expr->kind == ExprKind::Unary && expr->op == "&";
    const SemType *type = expr->rare->converted_from != nullptr ? expr->rare->converted_from : expr->sem;
    bool named = type->kind == SemKind::Function || expr->kind == ExprKind::StringLiteral;
    object = object || named || type->kind == SemKind::Array;
    bool part = object && ((expr->kind == ExprKind::Member && expr->op == "." && expr->auto_derefs == 0) ||
                           (expr->kind == ExprKind::Index && expr->lhs->sem->kind == SemKind::Array));

    bool inside = part || address || expr->kind == ExprKind::Cast || expr->kind == ExprKind::Binary;  // `text + 1`

    return inside ? holds_address(expr->lhs, part || address) : object && (named || names_variable(expr));
}

/**
 * Report `value`, checked and converted to `target`, if it is an address in the initializer of a `constexpr` object,
 * which holds no pointer but a null one (C23 6.7.2), once per object, with the words that declare one that may hold it.
 * A list inside a value, as a compound literal's, is another object's.
 */
void Checker::refuse_constexpr_address(const Expr *value, const SemType *target) {
    const DeclGroup *group = _at.constexpr_object;

    if (group == nullptr || (!is_pointer(target) && !is_record(target)) || !holds_address(value, false)) {
        return;
    }

    _at.constexpr_object = nullptr;
    const SemType *element = group->decl->sem;

    for (; element->kind == SemKind::Array; element = element->base) {
    }

    // A second `const` is one too many, and one before a pointer's declaration would be its pointee's.
    bool constant = (group->base->quals & QUAL_CONST) != 0 || is_pointer(element);
    bool at_file_scope = _at.function == nullptr && (group->storage & STORAGE_STATIC) == 0;
    std::string words = at_file_scope ? (constant ? "static" : "static const") : constant ? "" : "const";
    error(value->loc, "a 'constexpr' object cannot hold the address of a string, object or function (C23 6.7.2); " +
                          (words.empty() ? "leave out 'constexpr'" : "write '" + words + "' in place of 'constexpr'"));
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

    if (check_expr(init->expr) != nullptr && target != nullptr) {
        // A macro C cannot type, as one that expands to a brace list, is judged by initializing with it (spec 2.4).
        const MacroAnswer *answer = initializer_answer(init->expr, target);

        if (answer == nullptr) {
            if (!convert_value(init->expr, target, init->expr->loc) && _at.checking == nullptr) {
                refuse_constexpr_address(init->expr, target);
            }
        } else if (answer->value == nullptr) {
            std::string why = answer->problem.empty() ? "its expansion is more than one initializer"
                                                      : "libclang reports \"" + answer->problem + "\" for this initializer";
            note_unknown(_types.untold(why), "only the C compiler checks its conversion to '" + describe_type(target) + "'",
                         init->expr->loc);
        }
    }

    if (init->is_list) {
        check_initializer_list(*init, target);
    }
}

/** Check one statement and its children, then warn about ignored results (spec 6). */
void Checker::check_stmt(Stmt *stmt) {
    if (stmt == nullptr) {
        return;
    }

    Scoped statement(_at.statement, stmt);
    bool scoped = enter_jump_scope(stmt);
    note_jump(stmt);
    const Attribute *inline_attr = inline_statement(stmt);  // null unless [[inline]] marks a leaf statement
    size_t calls_before = _forced_calls;
    Scoped inlined(_at.in_inline_statement, inline_attr != nullptr);
    note_static_local(stmt);

    if (stmt->decl != nullptr) {
        check_group(stmt->decl);
    }

    check_for_init(stmt->init);
    check_statement_expr(stmt);
    check_expr(stmt->inc);

    if (stmt->kind == StmtKind::Expr) {
        warn_if_discarded(stmt->expr, &stmt->loc);
    } else if (stmt->kind == StmtKind::For) {
        warn_if_discarded(stmt->inc);
    }

    for (DeclGroup *element : stmt->elements) {
        if (element != nullptr) {
            check_group(element);
        }
    }

    // A `?:` meets its target within its statement's own expressions, so it is settled before the statements inside,
    // and its errors come in line order.
    settle_conditionals();

    if (inline_attr != nullptr && _forced_calls == calls_before) {
        error(inline_attr->loc, "'[[inline]]' statement calls no Cove function it can inline (spec 7.5)");
    }

    for (Stmt *item : stmt->items) {
        check_stmt(item);
    }

    check_stmt(stmt->body);
    check_stmt(stmt->else_body);

    if (scoped) {
        leave_jump_scope(stmt);
    }
}

// ---- must-use (spec 6)

/**
 * Warn about calls whose value `expr` throws away, looking through parentheses, commas, `?:`, `??` and chains
 * (spec 6). `cast_at` is the start of the statement `expr` is the whole of, where a `(void)` discards the value of a
 * call that only parentheses and chains surround; null for any other expression.
 */
void Checker::warn_if_discarded(const Expr *expr, const Loc *cast_at) {
    if (expr == nullptr) {
        return;
    }

    if (expr->kind == ExprKind::Paren || expr->kind == ExprKind::Chain) {
        warn_if_discarded(expr->lhs, cast_at);
    } else if (expr->kind == ExprKind::Comma) {
        // The left operand was handled when the comma was checked.
        warn_if_discarded(expr->rhs);
    } else if (expr->kind == ExprKind::Conditional || expr->kind == ExprKind::Coalesce) {
        warn_if_discarded(expr->lhs);
        warn_if_discarded(expr->rhs);
    } else if (expr->kind == ExprKind::Call) {
        warn_unused_result(expr, cast_at);
    } else if (expr->kind == ExprKind::Binary && expr->called->callee.has_receiver()) {
        warn_unused_operator(expr);
    }
}

/**
 * Warn about an operator trait's operator with a struct operand or on two `T`, a call of the impl's function, as about
 * a call of that function: unless it is `[[discardable]]`, which only a struct's impl can tell (spec 6.1, 8.8).
 */
void Checker::warn_unused_operator(const Expr *expr) {
    const Symbol *function = expr->called->callee.function();

    if (function == nullptr || !is_discardable(*function)) {
        warning(expr->loc, "result of '" + std::string(expr->op) +
                               "' is unused; cast it to (void) to discard it (spec 6)");
    }
}

/**
 * Warn if `call` calls a Cove function that returns a value and is not `[[discardable]]`, a bound's method that returns
 * one, or a C function its header marks must-use (spec 6.1, 8.7); with the fix that casts it at `cast_at`, unless null.
 */
void Checker::warn_unused_result(const Expr *call, const Loc *cast_at) {
    const Callee &called = call->called->callee;
    const Symbol *function = called.function();
    bool bound_call = called.kind == Callee::Kind::Bound && !is_void(call->sem);

    // A C function is must-use only if its header marks it so (spec 6.1); a bound's method always is (spec 8.7).
    if (function == nullptr && !bound_call && (called.c_name == nullptr || !called.c_name->must_use)) {
        return;
    }

    if (function != nullptr) {
        const SemType *type = decl_type(function->decl);
        bool returns_value = type->kind == SemKind::Function && !is_void(type->base);

        // A multi-value call outside the positions spec 6.4 allows was already reported as an error.
        bool misplaced = returns_value && type->base->kind == SemKind::Results && call->sem->kind != SemKind::Results;

        if (!returns_value || misplaced || is_discardable(*function)) {
            return;
        }
    }

    Ident callee = callee_ident(call);
    warning(callee.loc, "result of '" + callee.name + "()' is unused; cast it to (void) to discard it (spec 6)");

    if (cast_at != nullptr) {
        offer(*_at.module, "Cast to (void)", {{.at = *cast_at, .text = "(void)"}});
    }
}

const Decl *declaration_of(const Symbol *function) {
    const Symbol *trait = function != nullptr && function->impl != nullptr ? function->impl->trait : nullptr;
    // A function the trait does not declare, or declares with or without `self` or with another number of parameters,
    // is reported by trait conformance and keeps its own declaration.
    const Decl *declared = trait != nullptr ? find_trait_function(*trait->trait_def, function->name) : nullptr;
    bool same = declared != nullptr && declared->has_self == function->decl->has_self &&
                declared->type->params.size() == function->decl->type->params.size();

    return same ? declared : function != nullptr ? function->decl : nullptr;
}

bool exact_parameter(const Decl *decl, size_t index) {
    bool has = decl != nullptr && decl->is_function() && index < decl->type->params.size();

    return has && find_attribute(decl->type->params[index].attrs, "exact") != nullptr;
}

/** True if the function's declaration carries `[[discardable]]`, on the group or the declarator. */
bool Checker::is_discardable(const Symbol &function) {
    const Decl *decl = function.decl;
    bool on_group = decl != nullptr && decl->group != nullptr &&
                    find_attribute(decl->group->attrs, "discardable") != nullptr;

    return decl != nullptr && (find_attribute(decl->attrs, "discardable") != nullptr || on_group);
}

/**
 * Define in place each constant whose `object_use`, from name resolution and check_constants, is set, or that names
 * one so at any depth, giving it that one's; every other constant its types header defines (spec 7.4). The answer
 * follows from what the constants name alone, so a cycle's constants agree. Then report the placed_diagnostics.
 */
void Checker::place_constants() {
    // A constant that names one defined in place is defined in place too, until no more are.
    for (bool changed = true; std::exchange(changed, false);) {
        for (Symbol *constant : _constants) {
            for (const DeclarationUse &use : constant->declaration_uses) {
                if (constant->object_use.name.empty() && use.sym->is_constexpr_object() &&
                    !use.sym->object_use.name.empty()) {
                    constant->object_use = use.sym->object_use;
                    changed = true;
                }
            }
        }
    }

    _constants_placed = true;

    for (const auto &[constant, in_place, diagnostic] : _program.placed_diagnostics) {
        if (constant->is_types_header_constant() != in_place) {
            report_diagnostic(diagnostic);
        }
    }
}

/**
 * Type-check every module of the program, filling in Expr::sem and Expr::auto_derefs, once every enum's underlying type
 * is decided.
 *
 * @param program - the program to check.
 * @returns false if any error was reported.
 */
bool check_types(Program &program) {
    int errors_before = error_count();
    Checker checker(program);
    checker.open_enums();
    checker.lower_trait_arguments();
    checker.check_impls();
    checker.decide_enums(false);

    // The constants first, so that each is placed before the groups that name it are checked (spec 7.4).
    for (const auto &module : program.modules) {
        checker.check_constants(*module);
    }

    checker.place_constants();

    for (const auto &module : program.modules) {
        checker.check_module(*module);
    }

    checker.check_captures();
    checker.decide_enums(true);
    program.types.decide_enum = nullptr;
    close_written_names(program);  // which a copy's questions read (module_macros)

    for (const auto &module : program.modules) {
        checker.check_formats(*module);
    }

    checker.list_copies();
    checker.check_method_names();
    checker.check_other_tags();
    checker.check_inline_calls();
    order_definitions(program);
    checker.check_c_names();

    return error_count() == errors_before;
}

} // namespace cove
