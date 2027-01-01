// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <optional>
#include <ranges>

#include "sema/check_internal.h"
#include "sema/fixes.h"
#include "sema/lookup.h"
#include "sema/names.h"
#include "sema/tests.h"
#include "support/diag.h"

namespace cove {

namespace {

/** A callee as an argument diagnostic names it: `'f'` as written, or `the function` when it has no name, `(*fp)()`. */
std::string callee_name(const Ident &callee) {
    return callee.name.empty() ? "the function" : "'" + callee.name + "'";
}

/** Lowercase copy of `text`, for case-insensitive literal suffixes. */
std::string lowercase(std::string_view text) {
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

    return out;
}

/** The predefined identifier of the enclosing function's name (C23 6.4.2.2); gcc's two are rejected (spec 7.1). */
constexpr std::array<std::string_view, 1> FUNCTION_NAMES = {"__func__"};

/**
 * True if `expr` prints the name of the function it is in (spec 7.4): a call of the C implementation's `assert` (C23
 * 7.2), a macro of the system header in which `#include <assert.h>` defines it, whose condition C evaluates, as
 * NDEBUG drops it; or a predefined function name that no declaration of Cove or C gives.
 */
bool names_cove_function(const Program &program, const Expr &expr) {
    if (expr.kind == ExprKind::Call) {
        const CName *macro = expr.called->callee.c_name;
        bool standard = macro != nullptr && macro->kind == CKind::Macro && macro->system &&
                        macro->file == program.c_assert_file;
        bool evaluated = expr.args.size() == 1 && expr.args[0]->kind != ExprKind::MacroTokens;

        return standard && callee_ident(&expr).name == "assert" && evaluated;
    }

    const NamePath &name = expr.name;
    bool undeclared = name.to == Binding{};

    return expr.kind == ExprKind::Name && undeclared && name.segments.size() == 1 &&
           std::ranges::find(FUNCTION_NAMES, name.segments[0].name) != FUNCTION_NAMES.end();
}

/**
 * True if `path` names a variable no definition declares that its use reads (spec 2.4): a C variable, or a Cove one
 * declared `extern` without an initializer; every other declaration of a variable was checked as an object.
 */
bool declared_only_object(const NamePath &path) {
    const Symbol *sym = path.to.sym();
    const CName *c = path.to.c_name();
    const Decl *decl = sym != nullptr && sym->kind == SymbolKind::Variable ? sym->decl : path.to.decl();
    bool c_variable = c != nullptr && c->kind == CKind::Variable;

    return c_variable || (decl != nullptr && (decl->group->storage & STORAGE_EXTERN) != 0 && decl->init == nullptr);
}

/** True if a checked branch of the `?:` `expr` is a slice, so that it waits for a slice target (spec 7.14). */
bool has_slice_branch(const Expr *expr) {
    return slice_element(expr->lhs->sem) != nullptr || slice_element(expr->rhs->sem) != nullptr;
}

/** The method that a subscript of `type` calls: `name`, or its `_mut` twin on a container that is not const. */
std::string subscript_method(const SemType *type, const std::string &name) {
    const StdSubscripts *own = std_subscripts(type);
    bool writable = own != nullptr && own->owns && (type->quals & QUAL_CONST) == 0;

    return writable ? name + "_mut" : name;
}

} // namespace

bool converts_to_str(const Expr *expr) {
    if (expr != nullptr && expr->kind == ExprKind::Paren) {
        return converts_to_str(expr->lhs);
    }

    if (expr != nullptr && expr->kind == ExprKind::Conditional) {
        return converts_to_str(expr->lhs) || converts_to_str(expr->rhs);
    }

    const SemType *type = expr != nullptr && expr->kind == ExprKind::StringLiteral ? expr->sem : nullptr;

    return type != nullptr && type->kind == SemKind::Array && type->base->kind == SemKind::Builtin &&
           type->base->builtin == BuiltinKind::Char;
}

bool converts_to_slice(const Expr *expr, const SemType *element) {
    bool array = expr->sem->kind == SemKind::Array;
    const SemType *from = array ? expr->sem->base : slice_element(expr->sem);
    // An lvalue array of known length that is no string literal; a slice only when its element gains qualifiers.
    bool converts = array ? strip_parens(expr)->kind != ExprKind::StringLiteral && is_lvalue(expr) &&
                                (expr->sem->length.has_value() || expr->sem->untold_length)
                          : from != nullptr && element->quals != from->quals;

    return converts && adds_qualifiers(from, element);
}

const SemType *type_param_in(const SemType *type) {
    if (type == nullptr || type->kind == SemKind::Param) {
        return type;
    }

    for (const SemType *part : type_parts(type)) {
        if (const SemType *param = type_param_in(part)) {
            return param;
        }
    }

    return nullptr;
}

/** True if an operator around `at`'s expression, or a macro that has it as argument, may take a part of it. */
static bool is_operand(const Checking &at) {
    const Expr *outer = at.outer != nullptr ? at.outer->expr : nullptr;

    // `a ?? b` is printed as `a ? a : b`, with `a` in a temporary, and `a?.b` reads one too.
    if (outer == nullptr || outer->kind == ExprKind::Paren || outer->kind == ExprKind::Coalesce ||
        outer->kind == ExprKind::Chain) {
        return false;
    }

    bool argument = std::ranges::find(outer->args, at.expr) != outer->args.end();

    return argument ? outer->kind == ExprKind::Call && is_expansion_call(*outer)
                    : outer->lhs == at.expr || outer->cond == at.expr ||
                          (outer->rhs == at.expr && outer->kind != ExprKind::Index);
}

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
    // In an expansion call, what checking a member a function-like macro spells reports at its text, `.m`, is postponed
    // for where C leaves it a member, which printing tells (leaf_text, settle_expansion, spec 2.4); its object is
    // checked first, and what another declaration checked meanwhile reports is not postponed.
    bool member = expr->in_expansion && expr->kind == ExprKind::Member;
    const CName *macro = member ? c_meaning(*_at.module, expr->access->member.name).macro.name : nullptr;
    bool postponed = macro != nullptr && macro->function_like;
    std::optional<DiagnosticScope> scope;

    if (postponed) {
        check_unread(expr->lhs);
        auto &[_, diagnostics] = _program.postponed_members.emplace_back(expr, std::vector<Diagnostic>{});
        scope.emplace(diagnostics, expr->loc, expr->access->member.loc);
    }

    const Checking checking{expr, _at.checking};
    Scoped innermost(_at.checking, &checking);
    const SemType *type = compute_type(expr);
    using enum ExprKind;

    // Where an operator takes a macro's expansion apart, C has the type of the whole that nothing around it takes apart,
    // which an operator around this one asks about.
    // A call that is a statement, reported as one, stays `void`.
    bool valued = !after_error(type) && !(expr->kind == Call && is_void(type)) && !is_statement(expr);

    if (valued && !is_operand(checking) && taken_apart(expr) != nullptr) {
        const MacroAnswer *told = nullptr;
        const SemType *read = as_c_reads(nullptr, "", &told);
        type = read != nullptr ? read : _types.untold("a macro decides which operands C gives this operator");

        // The call's own question had the argument whole, as `x[0]` has it for `*p`.
        if (expr->kind == Call) {
            expr->addressable = told != nullptr && told->addressable;
            expr->null_pointer = told == nullptr || told->null_pointer ? NullAnswer::CannotTell : NullAnswer::No;
        }
    }

    // An operator's result is a value: it has no qualifiers, and an array is a pointer (C23 6.3.2.1).
    bool result = (expr->kind == Unary && expr->op != "*") || expr->kind == PostIncDec || expr->kind == Binary ||
                  expr->kind == Assign || expr->kind == Conditional || expr->kind == Comma || expr->kind == Cast ||
                  expr->kind == Coalesce || expr->kind == Chain;
    expr->sem = result ? _types.without_quals(_types.decayed(type)) : type;

    scope.reset();

    // A value C reads needs its type complete (spec 2.4): `*p`, a call's result, an `extern` variable's. Reported, it
    // is unknown, so no use of it reports it again; a results list keeps its values for its destructuring or return.
    bool value = (expr->kind == ExprKind::Unary && expr->op == "*") || expr->kind == ExprKind::Call ||
                 (expr->kind == ExprKind::Name && declared_only_object(expr->name));
    bool reported = value && expr != _at.unread && report_incomplete(expr->sem, expr->loc);

    if (reported && expr->sem->kind != SemKind::Results) {
        expr->sem = _types.unknown();
    }

    if (_at.function != nullptr && names_cove_function(_program, *expr)) {
        expr->rare.edit().in_function = _at.function;
    }

    note_call(expr, call_place());

    if (!_program.c_tags_read_otherwise.empty()) {
        _mentions.push_back({expr, _at.module, _at.function});
    }

    if (expr->kind == ExprKind::Call) {
        check_mock(_program, *_at.module, *expr, _at.function);
        check_forwarding(expr);
    }

    return expr->sem;
}

/**
 * check_expr of `expr`, whose value C does not read: the operand of `&`, `sizeof`, `alignof` or `typeof`, or the
 * object of `.`, `->` or `?.`, which needs no complete type itself (spec 2.4).
 */
const SemType *Checker::check_unread(Expr *expr) {
    Scoped unread(_at.unread, expr != nullptr ? strip_parens(expr) : nullptr);

    return check_expr(expr);
}

/**
 * check_expr of the operand of the `typeof` that `type` is, null when it is a type: C reads no value of it, but needs a
 * call's result complete (spec 2.4).
 */
const SemType *Checker::check_typeof(const Type &type) {
    Expr *expr = type.rare->typeof_expr;
    bool checked = expr == nullptr || expr->sem != nullptr;
    const SemType *sem = !checked && strip_parens(expr)->kind == ExprKind::Call ? check_expr(expr) : check_unread(expr);

    if (!checked && !is_unknown(sem)) {
        reject_unaddressable(expr, type.rare->typeof_unqual ? "typeof_unqual" : "typeof", type.loc);
    }

    return sem;
}

/** Dispatch on the expression kind to the helper that computes its type. */
const SemType *Checker::compute_type(Expr *expr) {
    switch (expr->kind) {
    case ExprKind::Name:
        return expr->name.rare->expansion_locals.empty() || expr->name.to.c_name()->function_like
                   ? used_name_type(expr)
                   : expansion_type(expr);
    case ExprKind::IntLiteral:
        return integer_literal_type(expr->text);
    case ExprKind::FloatLiteral:
        return float_literal_type(expr->text);
    case ExprKind::CharLiteral:
        return expr->text.starts_with('\'') ? _types.builtin(BuiltinKind::Int) : prefixed_character_type(expr->text);
    case ExprKind::StringLiteral:
        return string_literal_type(expr);
    case ExprKind::BoolLiteral:
        return _types.builtin(BuiltinKind::Bool);
    case ExprKind::NullptrLiteral:
        return _types.nullptr_type();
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
        return multi_value_result(expr, call_type(expr));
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
    case ExprKind::TypeArg:
        return sizeof_type(expr);
    case ExprKind::MacroTokens:
        return _types.unknown();
    case ExprKind::Coalesce:
        return coalesce_type(expr);
    case ExprKind::Chain:
        return chain_type(expr);
    }

    return _types.unknown();
}

/** The type of the single operand, for parentheses and postfix `++`/`--`. */
const SemType *Checker::operand_type(Expr *expr) {
    const SemType *operand = check_expr(expr->lhs);

    if (expr->kind == ExprKind::Paren) {
        return operand;
    }

    const std::string op(expr->op);

    if (check_written(expr->lhs, op, "C23 6.5.3.5", expr->loc) ||
        reject_type_parameter(operand, nullptr, expr->loc, "'" + op + "'")) {
        return _types.unknown();
    }

    const SemType *type = operands_type(OperatorForm::Postfix, op, expr->lhs, nullptr, expr->loc);

    return type != nullptr ? type : _types.unknown();
}

/**
 * Report an operation on a type parameter that no bound provides (spec 8.4): a generic body can only copy, assign,
 * take the address of and take the size of a value of type `T`, and use the methods and operators its bounds add,
 * which for `ops::Float` are the operations of FLOAT_OPERATIONS with a `T`, a literal, a vector or a matrix (spec 8.8).
 *
 * @param operand - the operand's type; `other` is a second operand, or null.
 * @param what - the operation as the message names it, such as `'+'` or `a call`.
 * @returns true if an operand is a type parameter whose bounds do not add the operation.
 */
bool Checker::reject_type_parameter(const SemType *operand, const SemType *other, const Loc &loc,
                                    const std::string &what) {
    // The operations C defines on real floating values, which the bound ops::Float adds on a `T` (spec 8.4, 8.8).
    constexpr std::array<std::string_view, 15> FLOAT_OPERATIONS = {"'+'",  "'-'",  "'*'",  "'/'",  "'=='", "'!='",
                                                                   "'<'",  "'<='", "'>'",  "'>='", "'+='", "'-='",
                                                                   "'*='", "'/='", "a cast"};

    for (const SemType *type : {operand, other}) {
        if (type == nullptr || type->kind != SemKind::Param) {
            continue;
        }

        const SemType *partner = type == operand ? other : operand;
        bool with_value = partner == nullptr || is_arithmetic(partner) || is_unknown(partner) ||
                          partner->kind == SemKind::Vector || partner->kind == SemKind::Matrix;

        if (is_float_param(type) && with_value && std::ranges::find(FLOAT_OPERATIONS, what) != FLOAT_OPERATIONS.end()) {
            continue;
        }

        const std::string &name = type->param->name.name;
        error(loc, what + " is not available for type parameter '" + name + "'; " +
                       (is_float_param(type) ? "its bound 'ops::Float' adds '+', '-', '*', '/', their compound "
                                               "assignments and the comparisons with another '" + name + "' or a "
                                               "number literal, '+', '-', '*' and '/' also with a vector or matrix "
                                               "of '" + name + "', unary '-' and '+', and casts to and from any "
                                               "arithmetic type (spec 8.4)"
                                             : "a generic body can only copy, assign, take the address of and take "
                                               "the size of a '" + name + "', and use what its bounds add (spec 8.4)"));

        return true;
    }

    return false;
}

/**
 * The shape rule converting `value` to `target` as if by assignment breaks. Vector: a vector converts only to a vector
 * of its lane count, and Lanes: of its lane type (same_lanes), also behind as many pointers as both types have (spec
 * 7.11). Matrix: a matrix converts only to and from its own type, also behind as many pointers and arrays as both types
 * have, qualifiers aside, or behind more on either side, as `int *` from `float<4,4> **` or `float<4,4> (*)[2]`, one
 * level of pointer converting to and from `void *` (spec 7.17). Undecided where a type parameter behind a pointer
 * decides, which each copy judges again (spec 8.4); None otherwise, also for a type Cove cannot tell and for a type
 * parameter itself, which spec 8.4 judges.
 */
ShapeRule Checker::shape_rule(const SemType *target, const SemType *value) {
    const SemType *to = _types.without_quals(target);
    const SemType *from = _types.without_quals(_types.decayed(value));
    int depth = 0;
    bool arrays = false;  // spec 7.11 looks through pointers only

    while (to->kind == from->kind && (to->kind == SemKind::Pointer || to->kind == SemKind::Array)) {
        arrays = arrays || to->kind == SemKind::Array;
        to = _types.without_quals(to->base);
        from = _types.without_quals(from->base);
        depth++;
    }

    // Past the levels both share, what a side's own pointers and arrays hold.
    auto held = [depth](const SemType *type) {
        while (depth > 0 && (type->kind == SemKind::Pointer || type->kind == SemKind::Array)) {
            type = type->base;
        }

        return type;
    };

    bool exempt = (is_void(to) && depth <= 1) || (is_void(from) && depth == 1) || is_unknown(to) || is_unknown(from);
    auto by_param = [](const SemType *type) {
        return type->kind == SemKind::Param || (type->kind == SemKind::Vector && type->base->kind == SemKind::Param);
    };
    bool param = by_param(held(to)) || by_param(held(from));
    bool matrix = held(to)->kind == SemKind::Matrix || held(from)->kind == SemKind::Matrix;
    bool vectors = to->kind == SemKind::Vector && from->kind == SemKind::Vector && !arrays;

    if (exempt || to == from) {
        return ShapeRule::None;
    }

    if (matrix && to->kind != SemKind::Param && from->kind != SemKind::Param) {
        return ShapeRule::Matrix;
    }

    if (vectors && (to->lanes != from->lanes || !same_lanes(to->base, from->base))) {
        return to->lanes != from->lanes ? ShapeRule::Vector : ShapeRule::Lanes;
    }

    return param && depth > 0 ? ShapeRule::Undecided : ShapeRule::None;
}

/**
 * Report converting `value` to `target` when either is a type parameter or a vector of its lanes and they differ (spec
 * 8.4), or when shape_rule finds two vectors of different lane counts or types (spec 7.11), and record what a `T *` converted
 * to another pointer type needs of T's argument. check_conversion calls it for every conversion as if by assignment,
 * and `?:` and [[exact]] arguments call it directly. True if it reported spec 8.4's error.
 */
bool Checker::check_type_parameter_conversion(const SemType *target, const SemType *value, const Loc &loc) {
    auto by_param = [](const SemType *t) {
        return t->kind == SemKind::Param || (t->kind == SemKind::Vector && t->base->kind == SemKind::Param);
    };
    ShapeRule rule = shape_rule(target, value);
    bool involved = (by_param(target) || by_param(value)) && rule != ShapeRule::Vector && rule != ShapeRule::Lanes;
    bool refused = involved && !is_unknown(target) && !is_unknown(value) && !same_type(target, value);

    if (refused) {
        std::string cast = ", as in '(" + describe_type(_types.without_quals(target)) + ")x'";
        std::string hint = is_float_param(target) && is_arithmetic(value)
                               ? "; a number literal becomes a '" + describe_type(_types.without_quals(target)) +
                                     "' bounded by 'ops::Float', and a cast converts any other arithmetic value" + cast
                           : is_float_param(value) && is_arithmetic(target) ? "; a cast converts it" + cast
                                                                            : "";
        error(loc, "cannot convert '" + describe_type(value) + "' to '" + describe_type(target) +
                       "': a type parameter converts only to and from itself" + hint + " (spec 8.4)");
    }

    const SemType *to = target;
    const SemType *from = _types.decayed(value);

    // A `T *` converted to a pointer to another type needs the qualifiers of T's argument there (spec 8.4); one the
    // body itself drops, as from a `const T *` to a `void *`, is check_conversion's error.
    bool param_pointer = to->kind == SemKind::Pointer && from->kind == SemKind::Pointer &&
                         from->base->kind == SemKind::Param && to->base->kind != SemKind::Param;

    if (param_pointer && (from->base->quals & ~to->base->quals) == 0) {
        add_copy_need({.param = from->base->param, .target = to, .loc = loc});
    }

    if (rule == ShapeRule::Vector) {
        error(loc, "cannot convert '" + describe_type(value) + "' to '" + describe_type(target) + "': a vector " +
                       "converts only to a vector of its lane count; spread it, as in '(Vec4){ v, 0 }', or swizzle " +
                       "it (spec 7.11)");
    } else if (rule == ShapeRule::Lanes) {
        error(loc, "cannot convert '" + describe_type(value) + "' to '" + describe_type(target) + "': a vector " +
                       "converts only to a vector of its lane type; " + lanes_advice(value, target) + " (spec 7.11)");
    }

    return refused;
}

bool Checker::same_lanes(const SemType *a, const SemType *b) {
    a = _types.without_quals(a);
    b = _types.without_quals(b);
    bool params = a->kind == SemKind::Param || b->kind == SemKind::Param;

    if (a == b || params || lane_bytes(a) != lane_bytes(b) || !is_integer(a) || !is_integer(b)) {
        return a == b || params;
    }

    auto is_unsigned = [&](const SemType *lane) {
        if (lane->builtin != BuiltinKind::Char) {
            return is_unsigned_builtin(lane->builtin);
        }

        // Whether `char` is signed is the target's to say, or a flag's, as -funsigned-char. Signed, the comparison is
        // 1 and the result a `void *`; unsigned, it is a null pointer constant, beside which the result is an `int *`.
        const MacroAnswer &answer = _program.c_reader->ask(
            *_at.module, probe_question(CQuestion::Kind::Value, result_probe("1 ? (void *)((char)-1 < 0) : (int *)1")));

        return answer.value != nullptr && is_pointer(answer.value) && !is_void(answer.value->base);
    };

    return is_unsigned(a) == is_unsigned(b);
}

std::string Checker::lanes_advice(const SemType *value, const SemType *target) {
    const SemType *from = _types.without_quals(value);
    const SemType *to = _types.without_quals(target);
    std::string type = describe_type(to);

    if (to->kind != SemKind::Vector) {
        return "a cast, as in '(" + type + ")p', reads the same bits";
    }

    bool sized = lane_bytes(from->base) == lane_bytes(to->base);
    bool integers = is_integer(from->base) && is_integer(to->base);
    std::string cast = "a cast, as in '(" + type + ")v', keeps the bits";
    std::string convert = "'__builtin_convertvector(v, " + type + ")' converts each lane's value";

    return !sized ? convert : integers ? cast : convert + ", and " + cast;
}

namespace {

/** True if `to` and `from` point, through as many pointers, to two instances of one generic struct (spec 7.1). */
bool other_instance_pointers(const SemType *to, const SemType *from) {
    if (to->kind != SemKind::Pointer || from->kind != SemKind::Pointer) {
        return false;
    }

    while (to->kind == SemKind::Pointer && from->kind == SemKind::Pointer) {
        to = to->base;
        from = from->base;
    }

    bool tags = to->kind == SemKind::Tag && from->kind == SemKind::Tag && !same_type(to, from);

    return tags && !to->tag->type_args.empty() && to->tag->sym == from->tag->sym;
}

}

/**
 * Check converting `value`, after convert_to_item, to `target` as if by assignment, an error at `loc`: spec 8.4's and
 * 7.11's rules, spec 7.17's matrix rule (shape_rule), leaving a conversion a type parameter decides to each copy (spec
 * 8.4), a pointer to an instance of a generic struct only to one to that instance (spec 7.1), and any pointer only to
 * one of a compatible type (pointers_convert) whose pointee has the qualifiers of its own, `atomic` aside (spec 7.1), a
 * pointer and a number not to each other, but a null pointer constant (`written`, the value's expression, null for
 * none) to a pointer and a pointer to a `bool`, then C23 6.5.17.2's, where a structure or union converts only to and
 * from a compatible one, with a note naming `to_str()` for a C string and `as_str()` for a string type meeting `Str`,
 * and for an argument (`argument`) at a header's transparent union, also a value that converts to one of its members'
 * types (spec 7.1); a type Cove cannot tell gives the value's reason, but a pointee and a `void` target are the C
 * compiler's. True if it reported spec 8.4's error or C23 6.5.17.2's, which spells an array as itself for a slice.
 */
bool Checker::check_conversion(const SemType *target, const SemType *value, const Loc &loc, bool argument,
                               const Expr *written) {
    bool refused = check_type_parameter_conversion(target, value, loc);
    const SemType *to = _types.without_quals(target);
    const SemType *from = _types.without_quals(_types.decayed(value));
    bool param = to->kind == SemKind::Param || from->kind == SemKind::Param;  // spec 8.4's error, reported above
    bool unknown_element = value->kind == SemKind::Array && is_unknown(value->base);  // reported where declared
    ShapeRule rule = shape_rule(target, value);

    if (rule == ShapeRule::Matrix) {
        error(loc, "cannot convert '" + describe_type(value) + "' to '" + describe_type(target) + "': " +
                       MATRIX_CONVERSION_RULE);

        return true;
    }

    bool pointers = is_pointer(to) && is_pointer(from);
    bool judged = (is_record(to) || is_record(from) || pointers) && !param && !is_void(to) && !unknown_element;
    // An argument for a header's transparent union parameter may also have a member's type (spec 7.1).
    bool transparent = argument && is_record(to) && to->tag->transparent;
    bool undecided = rule == ShapeRule::Undecided;
    Compatibility compatibility = judged ? judge_conversion(target, value, transparent, undecided) : Compatibility::Yes;
    bool instances = other_instance_pointers(to, from);

    // A type parameter behind a pointer decides how it converts, so each copy judges it again (spec 8.4).
    if (undecided && !instances) {
        add_copy_need({.target = target, .loc = loc, .value = value, .members = transparent});
    }

    // `const int *` to `int *`, where neither a function nor a type Cove cannot tell loses a qualifier (with_quals).
    bool dropped = pointers && to->base->kind != SemKind::Function &&
                   _types.with_quals(to->base, from->base->quals & ~QUAL_ATOMIC) != to->base;
    bool wrong = pointers && !instances && compatibility == Compatibility::No && rule == ShapeRule::None;

    // `Pool<int> *` to `Pool<int, uint64_t> *`, which the C compiler only warns about (spec 8.2).
    if (instances) {
        error(loc, "cannot convert '" + describe_type(value) + "' to '" + describe_type(target) + "': a pointer to " +
                       "an instance of a generic struct converts only to a pointer to that instance (spec 7.1)");
    } else if (dropped && !wrong) {
        // A cast is no advice where the types may differ otherwise too, as it would hide that.
        bool only_quals = compatibility == Compatibility::Yes && !undecided;
        error(loc, "cannot convert '" + describe_type(from) + "' to '" + describe_type(target) +
                       "': the conversion discards a qualifier of the type pointed to" +
                       (only_quals ? ", which only a cast may do" : "") + " (spec 7.1)");
    }

    if (compatibility == Compatibility::Unknown && !pointers) {
        note_unknown(value, "only the C compiler checks its conversion to '" + describe_type(target) + "'", loc);
    }

    // C may group an assignment beside a macro otherwise, as it may an operator (check_operands.cpp).
    bool assigned = _at.checking != nullptr && _at.checking->expr->kind == ExprKind::Assign;

    // A pointer beside a number, `f(n)` with an `int *` parameter: only a null pointer constant converts to a pointer,
    // and a pointer only to a `bool`.
    auto address = [](const SemType *type) { return is_pointer(type) || type->kind == SemKind::Nullptr; };
    bool to_bool = to->kind == SemKind::Builtin && to->builtin == BuiltinKind::Bool;
    bool null = address(to) && is_integer(from) && written != nullptr && null_pointer_constant(written) != false;
    // A vector and a number or a pointer, but a number for the lanes of an `ext_vector_type` one (spec 7.11).
    bool number = is_arithmetic(from);
    bool lanes = !refused && ((to->kind == SemKind::Vector && (address(from) || (number && !to->ext))) ||
                              (from->kind == SemKind::Vector && (address(to) || is_arithmetic(to))));
    bool apart = wrong || lanes || (!param && ((address(to) && number && !null) ||
                                               (address(from) && is_arithmetic(to) && !to_bool)));

    if ((!apart && (pointers || compatibility != Compatibility::No)) ||
        (assigned && as_c_reads(nullptr, apart ? "pointers" : "") != nullptr)) {
        return refused;
    }

    if (apart) {
        bool cast = is_pointer(to) && (is_integer(from) || (wrong && !dropped)) && written != nullptr &&
                    composed_part(written, to).empty();
        error(loc, "cannot convert '" + describe_type(from) + "' to '" + describe_type(target) + "': " +
                       (lanes         ? "a vector converts only to and from a vector of its lane count and type; braces "
                                        "give each lane, 'v[0]' reads one, and '==' and '!=' give one 'bool' for all"
                        : wrong       ? POINTER_CONVERSION_RULE
                        : address(to) ? "only a pointer or a null pointer constant converts to a pointer without a cast"
                                      : "a pointer converts to no number but a 'bool' without a cast") +
                       (cast ? cast_example(written, source_type(_program, *_at.module, to)) : "") +
                       (lanes ? " (spec 7.11)" : " (C23 6.5.17.2)"));
        const Expr *bare = written != nullptr ? strip_parens(written) : nullptr;
        bool address_of = is_pointer(to) && bare != nullptr && !uses_macro(bare) && bare->kind == ExprKind::Unary &&
                          bare->op == "&";
        const SemType *meant = address_of ? _types.decayed(bare->lhs->sem) : from;

        // `f(&array)` means `array`, which a cast is not.
        if (address_of && is_pointer(meant) && adds_qualifiers(meant->base, to->base)) {
            note(loc, "without the '&', the value has the type '" + describe_type(_types.without_quals(meant)) + "'");
        }

        return true;
    }

    const SemType *spelled = slice_element(to) != nullptr ? value : _types.decayed(value);
    error(loc, "cannot convert '" + describe_type(spelled) + "' to '" + describe_type(target) + "': " +
                   (transparent ? TRANSPARENT_UNION_RULE
                                : "a structure or union converts only to and from a compatible structure or union "
                                  "(C23 6.5.17.2)"));

    // std::string's `to_str()` views a `char *` or `const char *`; out of scope, the note names its module (spec 3.5).
    MemberLookup found = is_std_str(to) ? lookup_impl_member(_types.without_quals(value), "to_str") : MemberLookup{};
    const Module *module = found.function != nullptr ? found.function->impl->module : nullptr;

    if (module != nullptr && module->name == "std::string") {
        std::string hint = impl_in_scope(*_at.module, *module) ? "" : out_of_scope_hint("to_str", {module->name});
        note(loc, "a C string becomes a 'Str' with its method 'to_str()', which measures it with strlen; only a "
                  "string literal converts to 'Str' by itself (spec 7.7)" + hint);
    }

    // A string type's view converts by itself only as an argument; anywhere else `as_str()` writes it, where that
    // calls its impl of `AsStr` rather than an inherent `as_str`, naming the impl's module out of scope (spec 3.5, 7.7).
    const TraitFunctions *view =
        is_std_str(to) ? find_std_functions(functions_of(_impls, from), "std::string", "AsStr") : nullptr;

    if (view != nullptr && lookup_impl_member(from, "as_str").function == view->find("as_str")) {
        const Module &impl = *view->impl->module;
        std::string hint = impl_in_scope(*_at.module, impl) ? "" : out_of_scope_hint("as_str", {impl.name});
        note(loc, "'" + describe_type(from) + "' gives its 'Str' view with 'as_str()'; it becomes a 'Str' by itself "
                  "only as an argument whose parameter is declared 'Str' or is a lookup's key form 'Str' (spec 7.7)" +
                      hint);
    }

    // `fnmatch("*.txt", name, 0)`, whose parameter only a string that a zero byte ends fits.
    bool c_text = is_pointer(to) && to->base == _types.with_quals(_types.builtin(BuiltinKind::Char), QUAL_CONST);

    if (c_text && is_std_str(from)) {
        note(loc, "a 'Str' may lack the zero byte that ends a string in C: copy it with std::string's 'String::from', "
                  "which adds one, and use the copy's 'data()'");
    } else if (c_text && from->kind == SemKind::Tag && is_std(from->tag->sym, "std::string", "String")) {
        note(loc, "a 'String' gives its bytes, with the zero byte that ends a string in C, with its method 'data()'");
    }

    return true;
}

/**
 * How to write each struct that `value`, which does not convert to `target`, a struct or a pointer to one, composes and
 * that would convert, at any depth (spec 5.6): `'&x.a' or '&x.b.c'`; empty for none, or where no such part has an
 * address that keeps the qualifiers.
 */
std::string Checker::composed_part(const Expr *value, const SemType *target) {
    const SemType *from = value != nullptr && !value->made ? _types.decayed(value->sem) : target;
    const SemType *whole = is_pointer(from) ? from->base : from;
    const SemType *part = is_pointer(target) ? target->base : target;
    bool addressed = part == target || ((is_pointer(from) || is_lvalue(value)) && (whole->quals & ~part->quals) == 0);
    bool fits = is_record(whole) && is_record(part) && addressed && (whole->quals & QUAL_ATOMIC) == 0;
    std::string shown;

    for (auto level = fits ? next_depth({{.path = {}, .tag = whole->tag}}, *whole->tag) : std::vector<ComposedStruct>{};
         !level.empty(); level = next_depth(level, *whole->tag)) {
        for (const auto &entry : level | std::views::filter([&](const auto &each) { return each.tag == part->tag; })) {
            shown += (shown.empty() ? "'" : " or '") + std::string(part == target ? "" : "&") +
                     object_example(value, false) + "." + dotted_path(entry.path) + "'";
        }
    }

    return shown;
}

/**
 * Convert `value` to `target` (convert_to_item) and check the conversion (check_conversion), an error at `loc`, with a
 * note showing its address (address_example) or a part it composes (composed_part) where that converts, one saying why
 * the value is no slice where the target is one, and one that shows the element where that converts (note_element, spec
 * 7.14); `argument` for an argument of a call. True after an error, as check_conversion.
 */
bool Checker::convert_value(Expr *value, const SemType *target, const Loc &loc, bool argument) {
    convert_to_item(value, target);
    bool refused = check_conversion(target, value->sem, loc, argument, value);

    if (refused && is_pointer(target) && adds_qualifiers(value->sem, target->base) && !address_example(value).empty()) {
        note(loc, "the address of '" + address_example(value).substr(2) + " is " + address_example(value));
    }

    if (std::string part = refused ? composed_part(value, target) : ""; !part.empty()) {
        note(loc, "a struct does not convert to one that it composes; write its part, " + part + " (spec 5.6)");
    }

    if (refused && slice_element(target) != nullptr) {
        note_slice_refusal(strip_parens(value), slice_element(target), loc);
    }

    bool meant = refused && element_converts(pointed_element(value), target);
    note_element(value, loc, meant ? std::optional(true) : std::nullopt);

    return refused;
}

/** True if `value` is a parameter declared as an array, a pointer that is not to one object. */
static bool array_parameter(const Expr *value) {
    const Param *param = strip_parens(value)->name.to.param();

    return param != nullptr && param->type->kind == TypeKind::Array;
}

/**
 * The type of `(*p)[i]`, or of an element of `(*p)[a:b]`, when `value`, checked, is `p[i]` or `p[a:b]` with `p` a
 * pointer to a type that has the subscript (std_subscripts, slice_view), else null (spec 7.14): also where a parameter
 * `p` is written as an array.
 */
const SemType *Checker::pointed_element(const Expr *value) {
    const Expr *e = value != nullptr ? strip_parens(value) : nullptr;
    bool written = e != nullptr && e->kind == ExprKind::Index && !e->made && !e->lhs->made;
    const SemType *type = written && is_pointer(e->lhs->sem) && !array_parameter(e->lhs) ? e->lhs->sem->base : nullptr;
    const StdSubscripts *own = std_subscripts(type);

    // A container has `[a:b]` by its impl, with or without a row for `[i]`.
    if (own == nullptr || (e->op == ":" && own->owns)) {
        return type != nullptr && e->op == ":" ? slice_view(type, true).element : nullptr;
    }

    return is_std_str(type) ? _types.with_quals(_types.builtin(BuiltinKind::Char), QUAL_CONST)
                            : _types.with_quals(type->tag->type_args[0], own->owns ? type->quals & QUAL_CONST : 0);
}

/**
 * After an error at `loc` that `value` causes, a note that shows its pointed_element, if it has one and `fits` is not
 * none, as for an element that would not do either. There is none where `p[i]` spans lines, which a note cannot show,
 * or a `?.` in `p` may give a null pointer, which `*p` would read through. The fix that writes the element comes where
 * that solves the error (`fits`), the type owns its elements, as a pointer to a view is often one to an array of them,
 * and has the modules of its subscript in scope, and the pointer's text has no macro.
 */
void Checker::note_element(const Expr *value, const Loc &loc, std::optional<bool> fits) {
    const Expr *e = strip_parens(value);
    const SemType *element = pointed_element(value);
    bool shown = element != nullptr && fits && e->loc.file->text.find('\n', e->begin) >= e->end;

    for (const Expr *part = shown ? e : nullptr; part != nullptr; part = part->lhs) {
        shown = shown && !part->null_safe;
    }

    if (!shown) {
        return;
    }

    const SemType *type = e->lhs->sem->base;
    const SourceFile &file = *e->loc.file;
    std::string pointer = file.text.substr(e->lhs->begin, e->lhs->end - e->lhs->begin);
    std::string position = file.text.substr(e->lhs->end, e->end - e->lhs->end);
    std::string meant = "'(*" + pointer + ")" + position + "'";
    std::string says = e->op == ":" ? "; a part of the '" + describe_type(type) + "' it points to is " + meant
                                    : ", so '" + pointer + position + "' is a whole '" + describe_type(type) +
                                          "', as in C; an element of the one '" + pointer + "' points to is " + meant +
                                          ", of type '" + describe_type(element) + "'";
    note(loc, "'" + pointer + "' is a pointer" + says + " (spec 7.14)");
    const StdSubscripts *own = std_subscripts(type);
    bool scoped = e->op == ":" ? sub_slice_imports(type)->empty() : impl_in_scope(*_at.module, *type->tag->sym->module);
    bool offered = *fits && (own == nullptr || own->owns) && scoped;

    if (offered && !uses_macro(e->lhs)) {
        offer(*_at.module, "Write " + meant,
              {{loc_at(file, e->lhs->begin), 0, "(*"}, {loc_at(file, e->lhs->end), 0, ")"}});
    }
}

/** Whether a value of type `from`, decayed, converts to `to` as if by assignment; one is a pointed_element or null. */
bool Checker::element_converts(const SemType *from, const SemType *to) {
    return from != nullptr && to != nullptr &&
           (same_type(from, to) ||
            (is_arithmetic(from) && is_arithmetic(to) && !holds_param(from) && !holds_param(to)) ||
            (is_pointer(from) && is_pointer(to) && adds_qualifiers(from->base, to->base)));
}

/**
 * Whether `(*p)[i]` in place of the `p[i]` that `member` looks into solves the error that it has no such member to
 * read, write or, if `called`, call; none where the element has no member of that name either. For a method that a
 * bound of a type parameter declares it is false, a note without a fix, as its call is not judged here.
 */
std::optional<bool> Checker::element_member(const Expr *member, bool called) {
    Expr read = *member;  // member_target counts pointer levels in it
    const SemType *element = pointed_element(member->lhs);
    const SemType *object = element != nullptr ? member_target(&read, element) : nullptr;
    MemberLookup found = object == nullptr   ? MemberLookup{}
                         : is_record(object) ? lookup_member(*object->tag, read.access->member, called)
                                             : lookup_impl_member(object, read.access->member.name);
    using enum MemberLookup::Outcome;
    auto declares = [&](const NamePath &bound) { return bound_function(bound, read.access->member.name) != nullptr; };
    bool bound = object != nullptr && object->kind == SemKind::Param &&
                 std::ranges::any_of(object->param->bounds, declares);
    bool dot = read.op == ".";
    bool written = false;  // what it is part of, as in `p[i].row[0] = 3`

    for (const Checking *in = _at.checking, *by = in->outer; by && by->expr->lhs == in->expr; in = by, by = by->outer) {
        written = written || by->expr->kind == ExprKind::Assign || by->expr->op == "++" || by->expr->op == "--";
    }

    bool solves = found.outcome == Field ? (!called || is_callable(found.field->type)) && (dot || found.path.empty()) &&
                                               (!written ||
                                                modifiable(_types.with_quals(found.field->type, object->quals)))
                                         : found.outcome == Method && called && dot && found.function->decl->has_self &&
                                               (found.function->decl->const_self || (object->quals & QUAL_CONST) == 0);

    return !bound && (found.outcome == NotFound || found.outcome == Incomplete) ? std::nullopt : std::optional(solves);
}

const SemType *held_object(const Expr *value) {
    return is_pointer(value->sem) && !array_parameter(value) ? value->sem->base : value->sem;
}

/** The program's module named `name`, or null. */
static const Module *find_module(const Program &program, std::string_view name) {
    auto found = std::ranges::find_if(program.modules, [&](const auto &module) { return module->name == name; });

    return found != program.modules.end() ? found->get() : nullptr;
}

/**
 * What `x[a:b]` lacks on an `x` of type `type` (spec 3.5, 7.14): the imports that would bring the impls it calls
 * into scope, a container's by slice_view before std::slice's, which that one may bring too; none, not an empty list,
 * for a type without `[a:b]`.
 */
std::optional<std::vector<std::string>> Checker::sub_slice_imports(const SemType *type) {
    const StdSubscripts *own = std_subscripts(type);
    const TraitFunctions *given = slice_view(type, true).functions;
    std::vector<std::string> homes;

    if (given != nullptr) {
        homes = {given->impl->module->name, "std::slice"};
    } else if (type->kind == SemKind::Array || (own != nullptr && !own->owns)) {
        homes = {is_std_str(type) ? "std::string" : "std::slice"};
    } else {
        return std::nullopt;
    }

    std::vector<std::string> missing;
    const Module *imported = nullptr;  // by the import that `missing` ends with

    for (const std::string &name : homes) {
        const Module *module = find_module(_program, name);
        bool brought = module != nullptr && imported != nullptr && brings_impls(*imported, *module);

        if (!brought && (module == nullptr || !impl_in_scope(*_at.module, *module))) {
            missing.push_back(name);
            imported = module;
        }
    }

    return missing;
}

/**
 * Note at `loc` why `value`, checked, is no slice of `element`, or the slice of it that would do, `x[:]`, with the
 * imports that are missing (sub_slice_imports, spec 3.5, 7.14).
 */
void Checker::note_slice_refusal(const Expr *value, const SemType *element, const Loc &loc) {
    bool array = value->sem->kind == SemKind::Array;
    const SemType *object = held_object(value);
    SliceView view = slice_view(object, true);
    bool first_element = is_pointer(value->sem) && adds_qualifiers(value->sem->base, element);

    if (value->kind == ExprKind::StringLiteral) {
        note(loc, "a string literal converts to 'Str', never to a slice (spec 7.14)");
    } else if (array && !is_lvalue(value)) {
        note(loc, "the array belongs to a value that is not an lvalue, which ends with its full expression; store the "
                  "value in a variable first (spec 7.14)");
    } else if (adds_qualifiers(view.element, element)) {
        std::vector<std::string> homes = sub_slice_imports(object).value();
        std::string imports;

        for (const std::string &home : homes) {
            imports += (imports.empty() ? " with 'import " : " and 'import ") + home + ";'";
        }

        note(loc, "the slice of its elements is '" + object_example(value, true) + "[:]'" + imports +
                      "; a container becomes its slice by itself only as an argument for a parameter declared as a "
                      "slice, never through a pointer, and a writable slice only when it is an lvalue (spec 7.14)");
    } else if (view.element != nullptr && !first_element) {
        note(loc, "a '" + describe_type(object) + "' gives a slice of '" + describe_type(view.element) +
                      "', which converts only to a slice of that type, to which qualifiers such as 'const' may be "
                      "added, but not 'atomic' (spec 7.14)");
    } else if (array && !value->sem->length.has_value() && !value->sem->untold_length) {
        note(loc, "'" + describe_type(value->sem) + "' has no length to give the slice (spec 7.14)");
    } else {
        note_slice_type(value->sem, element, loc);
    }
}

/** Note at `loc` why a value of type `type` is no slice of `element`, if an array, a slice or a pointer (spec 7.14). */
void Checker::note_slice_type(const SemType *type, const SemType *element, const Loc &loc) {
    if (type->kind == SemKind::Array || slice_element(type) != nullptr) {
        note(loc, "an array or slice converts only to a slice of its own element type, to which qualifiers such as "
                  "'const' may be added, but not 'atomic' (spec 7.14)");
    } else if (is_pointer(type) && (std_subscripts(type->base) == nullptr || adds_qualifiers(type->base, element))) {
        note(loc, "a pointer has no length, and neither has a parameter declared as an array, which C makes a "
                  "pointer; write the slice with its length: '(Slice<" + describe_type(element) + ">){ p, n }' "
                  "(spec 7.14)");
    }
}

/**
 * Check the arguments of `call` against `function`, the callee's type, after its first `skipped` parameters, `self`
 * (spec 3.4, 7.6): that its callee, unless Cove cannot type it, is a function or a pointer to one, a `T` reported by
 * reject_type_parameter (spec 3.4, 8.4); that it names arguments only with a `declaration` (spec 7.16), that none is a
 * type, their number, which a default of `declaration` may lower, unchecked with a named argument not finished or with
 * names and too few, the parameter each takes (place_arguments, spec 7.15, 7.16), and each one's conversion at its
 * parameter: a string literal becomes a `Str` (spec 7.7), a value of a string type its view where the callee declares
 * the parameter `Str` (view_as_str, spec 7.7), a value its key form for a parameter a `Key` bound names as one
 * (view_as_key, spec 7.7, 8.8), then an [[exact]] parameter of `declaration` takes no conversion (spec 7.13), and at
 * any other a container becomes its slice where the callee declares the parameter a slice (view_as_slice, spec 7.14)
 * and the value goes to check_conversion. The arguments of a format wait for check_formats (note_format, spec 7.6). A
 * callee of unknown type, such as a function-like macro, takes any.
 */
void Checker::check_call_arguments(Expr *call, const SemType *function, size_t skipped, const Decl *declaration) {
    const SemType *pointer = _types.decayed(function);
    bool callable = is_pointer(pointer) && pointer->base->kind == SemKind::Function;
    Ident callee = callee_ident(call);

    // Only a function or a pointer to one is called; a callee of no Cove type takes any call (spec 3.4).
    if (!callable && !is_unknown(function)) {
        if (!reject_type_parameter(function, nullptr, callee.loc, "a call")) {
            error(callee.loc, "a call needs a function or a pointer to one, but " +
                                  (callee.name.empty() ? std::string("the callee") : "'" + callee.name + "'") +
                                  " has type '" + describe_type(function) + "' (spec 3.4)");
        }

        return;
    }

    // A named argument needs a Cove declaration's parameter names (spec 7.16); a callee untyped without a reason gets
    // no error here, as it has its own (a name or member nothing declares) or one the C compiler gives (`(*5)(…)`).
    if (!call->called->arg_names.empty() && declaration == nullptr &&
        !(is_unknown(function) && function->reason.empty())) {
        error(call->called->arg_names[0].name.loc, callee_name(callee_ident(call)) +
              " takes no named arguments: only a call by name of a function Cove declares at file scope, in an impl or "
              "in a trait has the parameter names they need (spec 7.16)");

        return;
    }

    if (!callable) {
        return;
    }

    const std::vector<Expr *> &args = call->args;
    const std::vector<const SemType *> &params = pointer->base->params;
    // The parameter types as the callee declares them, a type parameter left as itself, which no view converts to.
    const SemType *declared = declaration != nullptr ? decl_type(declaration) : pointer->base;
    auto type_arg = std::ranges::find(args, ExprKind::TypeArg, &Expr::kind);

    if (type_arg != args.end()) {
        error((*type_arg)->loc, "a type cannot be an argument of " + callee_name(callee_ident(call)) + ", which is a " +
                                    "function; only a function-like macro takes one (spec 2.4)");

        return;
    }

    bool miscounted = check_argument_count(call, *pointer->base, skipped, declaration);

    // Each written argument's parameter, by position or by name, and the defaults of those left out (spec 7.15, 7.16).
    bool placed = miscounted ? call->called->arg_names.empty()
                             : declaration == nullptr || call->forwards_va ||
                                   place_arguments(call, skipped, *declaration);

    // A name not finished offers its parameters with their types at this call, as `Self` is in a trait impl (7.16).
    for (ArgName &named : call->called.edit().arg_names) {
        for (const Param &param : named.offered) {
            named.offered_types.push_back(params[static_cast<size_t>(&param - declaration->type->params.get().data())]);
        }
    }

    if (!placed) {
        return;
    }

    size_t first_named = args.size() - call->called->arg_names.size();
    // A forwarded va_list stands for the arguments of `...`, never for a parameter, also after too few (spec 7.6).
    size_t written = args.size() - (call->forwards_va ? 1 : 0);

    for (size_t i = 0; i < written; i++) {
        size_t at = skipped + call->argument_position(i);

        if (at >= params.size()) {
            break;  // the arguments of `...`; positions only grow
        }

        // A named argument has its parameter's type at this call, as `Self` is in a trait impl (spec 7.16).
        ArgName *named = i < first_named ? nullptr : &call->called.edit().arg_names[i - first_named];

        if (named != nullptr) {
            named->type = params[at];
        }

        // A fitted constant of an inferred call is checked as an [[exact]] argument is, with its own ending (8.3).
        auto fitting = _fitting_constants.extract(args[i]);
        bool exact = exact_parameter(declaration, at);

        // A value of a string type becomes its view for a parameter declared `Str` (spec 7.7), [[exact]] or not, its
        // member at the call's `(`, where no name is written (index accesses).
        if (at < declared->params.size() && is_std_str(declared->params[at])) {
            view_as_str(call->args.edit()[i], call->loc);
        }

        // A value becomes its form for a parameter a Key bound names as its key form (spec 7.7, 8.8).
        const SemType *form = at < declared->params.size() ? _types.without_quals(declared->params[at]) : nullptr;

        if (form != nullptr && form->kind == SemKind::Param && form->param->key_trait != nullptr) {
            view_as_key(call->args.edit()[i], params[at], *form->param->key_trait, call->loc);
        }

        if (exact || !fitting.empty()) {
            // An exact argument converts to `Str` only, never to a slice (spec 7.13).
            if (slice_element(params[at]) == nullptr) {
                convert_to_item(args[i], params[at]);
            }

            // A named argument is named as it is written (spec 7.16).
            std::string which = named != nullptr ? "'." + named->name.name + "'" : std::to_string(i + 1);
            check_exact_argument(args[i], params[at],
                                 ExactNames{"argument " + which + " of '" + declaration->name.name + "'",
                                            exact ? "its [[exact]] parameter" : "its parameter", "argument",
                                            exact ? "" : fitting.mapped()});
        } else {
            // A container becomes its slice for a parameter declared as one (spec 7.14).
            if (at < declared->params.size() && slice_element(declared->params[at]) != nullptr) {
                view_as_slice(call->args.edit()[i], params[at], call->loc);
            }

            convert_value(args[i], params[at], args[i]->loc, true);
        }
    }

    if (!miscounted) {
        note_format(call, *pointer->base, skipped, declaration);
    }
}

/**
 * Report a `call` whose number of arguments `function`, the callee's function type, does not take after its first
 * `skipped` parameters, a default of `declaration` lowering the least (spec 7.6, 7.15). Unchecked with a named argument
 * not finished, which the parser reported, and with names and too few, whose placement names the parameters left out
 * (spec 7.16).
 *
 * @returns true if it reports an error.
 */
bool Checker::check_argument_count(const Expr *call, const SemType &function, size_t skipped,
                                   const Decl *declaration) {
    // A forwarded va_list stands for the arguments of `...`; check_forwarding reports one passed to a callee without.
    bool at_least = function.variadic && !call->forwards_va;
    size_t needed = function.params.size() - skipped;
    size_t given = call->args.size() - (call->forwards_va ? 1 : 0);
    // A parameter with a default may be left out (spec 7.15).
    size_t least = declaration == nullptr ? needed : static_cast<size_t>(std::ranges::count(
        declaration->type->params | std::views::drop(skipped), nullptr, &Param::default_value));
    bool unfinished = !std::ranges::all_of(call->called->arg_names, &ArgName::finished);
    bool miscounted = !unfinished && (function.variadic || !call->forwards_va) &&
                      ((given < least && call->called->arg_names.empty()) || (given > needed && !at_least));

    if (miscounted) {
        report_argument_count(call, least, needed, given, at_least);
    }

    return miscounted;
}

/**
 * Report that `call` passes `given` arguments where its callee takes from `least` to `needed`, or with `at_least`
 * `needed` or more: at the first argument too many, else at the callee.
 */
void Checker::report_argument_count(const Expr *call, size_t least, size_t needed, size_t given, bool at_least) {
    Ident callee = callee_ident(call);
    std::string range = least < needed && !at_least ? std::to_string(least) + " to " : "";
    std::string count = range + std::to_string(needed) + (needed == 1 && range.empty() ? " argument" : " arguments");
    std::string takes = (at_least ? "at least " : "") + (needed == 0 ? "no arguments" : count);
    std::string forwarded = call->forwards_va ? " before the forwarded va_list" : "";
    std::string message = callee_name(callee) + " takes " + takes + forwarded + ", but " + std::to_string(given) +
                          (given == 1 ? " was" : " were") + " given";

    error(given > needed ? call->args[needed]->loc : callee.loc, message + (call->forwards_va ? " (spec 7.6)" : ""));
}

/**
 * Place the written arguments of `call` on the parameters of `declaration` after its first `skipped`, `self` (spec
 * 7.15): each positional one takes the next parameter in order, each named one its parameter (name_arguments, spec
 * 7.16), and each parameter left out must have a default, else it is an error at the callee. Sets `CallDetails::filled`
 * when some parameter is left out: one entry per parameter after `self`, null where the next written argument goes,
 * else the parameter whose default goes there; clears it otherwise.
 *
 * @returns false when a parameter without a default is left out, or name_arguments returns false.
 */
bool Checker::place_arguments(Expr *call, size_t skipped, const Decl &declaration) {
    const std::vector<Param> &params = declaration.type->params;
    size_t positional = std::min(skipped + call->args.size() - call->called->arg_names.size(), params.size());
    std::vector<bool> passed(params.size(), false);
    std::fill(passed.begin() + static_cast<std::ptrdiff_t>(skipped),
              passed.begin() + static_cast<std::ptrdiff_t>(positional), true);

    if (!name_arguments(call, skipped, declaration, passed)) {
        return false;
    }

    std::vector<const Param *> filled;

    for (size_t i = skipped; i < params.size(); i++) {
        if (!passed[i] && params[i].default_value == nullptr) {
            std::string name = params[i].name.name.empty() ? "parameter " + std::to_string(i - skipped + 1)
                                                           : "'" + params[i].name.name + "'";
            error(callee_ident(call).loc, "this call of " + callee_name(callee_ident(call)) + " leaves out " + name +
                                              ", which has no default (spec 7.15)");

            return false;
        }

        filled.push_back(passed[i] ? nullptr : &params[i]);
    }

    bool all = std::ranges::count(filled, nullptr) == std::ssize(filled);
    call->called.set(&CallDetails::filled, all ? std::vector<const Param *>{} : filled);

    return true;
}

/**
 * Give each named argument of `call` the parameter of `declaration` its name names, after the first `skipped`, and mark
 * it in `passed` (spec 7.16): a name no parameter has, a parameter given before and one before the previous argument's
 * are errors, each reported, the names after it going on from the previous good one. A name not finished gets the
 * parameters it may take there as `offered`: from the one after the previous argument's to the first without a
 * default, which it cannot leave out, and before the next name's.
 *
 * @returns false after an error, or when a name is not finished, so that a call being typed is not placed.
 */
bool Checker::name_arguments(Expr *call, size_t skipped, const Decl &declaration, std::vector<bool> &passed) {
    const std::vector<Param> &params = declaration.type->params;
    std::string callee = callee_name(callee_ident(call));
    size_t next = skipped + call->args.size() - call->called->arg_names.size();  // the first parameter a name may take
    ArgName *typed = nullptr;  // a name not finished, offered the parameters up to the next name's

    for (ArgName &named : call->called.edit().arg_names) {
        if (!named.finished) {
            auto from = params.begin() + static_cast<std::ptrdiff_t>(std::min(next, params.size()));
            auto needed = std::ranges::find(from, params.end(), nullptr, &Param::default_value);
            named.offered = std::span(from, needed == params.end() ? needed : needed + 1);
            typed = &named;

            continue;
        }

        const std::string &name = named.name.name;
        auto found = std::ranges::find(params.begin() + static_cast<std::ptrdiff_t>(skipped), params.end(), name,
                                       [](const Param &param) { return param.name.name; });
        auto at = static_cast<size_t>(found - params.begin());

        if (found == params.end()) {
            error(named.name.loc, callee + " has no parameter '" + name + "' (spec 7.16)");
            note(declaration.name.loc, callee + " is declared here");
            suggest_spelling(*_at.module, named.name, {}, [&](const std::string &meant) {
                auto is_meant = [&](const auto &each) { return each.name.name == meant; };

                return std::ranges::any_of(params | std::views::drop(next), is_meant) &&
                       std::ranges::none_of(call->called->arg_names, is_meant);
            });

            continue;
        }

        if (typed != nullptr) {
            typed->offered = typed->offered.first(std::min(typed->offered.size(), std::max(at, next) - next));
            typed = nullptr;
        }

        if (passed[at] || at < next) {
            error(named.name.loc, passed[at] ? callee + " is given '" + name + "' twice (spec 7.16)"
                                             : "'" + name + "' comes before '" + params[next - 1].name.name +
                                                   "' among the parameters of " + callee +
                                                   ", so its argument goes first (spec 7.16)");

            continue;
        }

        named.param = &*found;
        named.position = at - (declaration.has_self ? 1 : 0);
        passed[at] = true;
        next = at + 1;
    }

    // A name not finished or in error has no parameter.
    return std::ranges::find(call->called->arg_names, nullptr, &ArgName::param) == call->called->arg_names.end();
}

/** An assignment has the unqualified type of its left operand; unknown after an error it reports at an operand. */
const SemType *Checker::assign_type(Expr *expr) {
    const SemType *target = check_expr(expr->lhs);
    const SemType *value = check_expr(expr->rhs);
    const std::string op(expr->op);
    // `=` converts its value; any other operator has rules for its operands.
    bool failed = false;

    // A compound assignment is no matrix operator; the operator written out is (spec 7.17).
    if (op != "=" && (target->kind == SemKind::Matrix || value->kind == SemKind::Matrix)) {
        error(expr->loc, "'" + op + "' does not take a matrix; write the operator out, as in 'm = m * n' (spec 7.17)");

        return _types.unknown();
    }

    if (op != "=") {
        bool rejected = reject_type_parameter(target, value, expr->loc, "'" + op + "'");
        failed = rejected ||
                 operands_type(OperatorForm::Compound, op, expr->lhs, expr->rhs, expr->loc) == nullptr;

        // Only the value converts: a literal becomes a `T` target's type, and a `T` value takes a cast (spec 8.4).
        if (!rejected && is_float_param(target)) {
            convert_value(expr->rhs, _types.without_quals(target), expr->loc);
        } else if (!rejected && target->kind != SemKind::Vector && is_float_param(value)) {
            check_type_parameter_conversion(target, value, expr->loc);
        }
    } else {
        const SemType *element = pointed_element(expr->lhs);

        if (convert_value(expr->rhs, target, expr->loc) && element_converts(_types.decayed(expr->rhs->sem), element)) {
            note_element(expr->lhs, expr->loc, modifiable(element));
        }
    }

    if (!failed && op != "=" && target->kind == SemKind::Vector) {
        // `v += p` checks the lane counts as `v + p` does.
        vector_operator_type(expr, _types.without_quals(target), _types.without_quals(value));
    }

    // A write into a swizzle of several lanes stores into its lanes, unless its object is itself such a value (7.11).
    const Expr *written = strip_parens(expr->lhs);

    if (check_written(expr->lhs, op, "C23 6.5.17.1", expr->loc)) {
        failed = true;
    } else if (lane_group_of(written) == written) {
        swizzle_write(expr);
    }

    return failed ? _types.unknown() : target;
}

/**
 * `sizeof` and `alignof` have type `unsigned long`, the `size_t` of LP64, which every target Cove has (spec 2.7); a type
 * as a call argument has none. The operand is still checked, and a C tag with no definition the module's C reads is
 * incomplete there (spec 2.4).
 */
const SemType *Checker::sizeof_type(Expr *expr) {
    check_unread(expr->lhs);
    check_type_exprs(expr->type);
    const SemType *measured = expr->kind == ExprKind::SizeofExpr ? expr->lhs->sem
                              : expr->kind != ExprKind::TypeArg  ? lower_type(expr->type)
                                                                 : nullptr;

    report_incomplete(measured, expr->loc);

    if (expr->kind == ExprKind::SizeofExpr) {
        reject_unaddressable(expr->lhs, "sizeof", expr->loc);
    }

    return expr->kind == ExprKind::TypeArg ? _types.unknown() : _types.builtin(BuiltinKind::UnsignedLong);
}

/**
 * Warn at `path`, a use of a generic function, or of another module's exported `inline` function, which gives this
 * module a copy of its body, when that body reaches a `##` whose operands only another macro's expansion gives
 * (DeclDetails::unseen_paste): Cove cannot tell which names it forms, which the copy's guards would cover (spec 8.5).
 */
void Checker::warn_unseen_paste(const NamePath &path) {
    const Symbol &function = *path.to.sym();
    const Decl *body = function.definition;
    bool copied = function.is_generic() || (function.is_exported_inline() && function.module != _at.module);

    if (body == nullptr || !copied || body->rare->unseen_paste.name.empty()) {
        return;
    }

    std::string copy = function.module->name + "::" + function.name;

    for (size_t i = 0; i < path.type_args.size(); i++) {
        copy += (i == 0 ? "<" : ", ") + describe_type(lower_type(path.type_args[i])) + (i + 1 == path.type_args.size() ? ">" : "");
    }

    warning(path.loc(), "Cove cannot tell which names '" + body->rare->unseen_paste.name + "' forms with '##' in the " +
                            "expansion of '" + body->rare->unseen_paste_via + "', so a macro of this module's C file " +
                            "spelled so may reach the copy of '" + copy + "' (spec 8.5)");
}

/**
 * True if `expr` holds a name nothing declares, `name` where that is not empty, which report_names reports as not
 * declared (spec 2.4).
 */
bool Checker::holds_undeclared(const Expr *expr, const std::string &name) {
    bool found = expr->kind == ExprKind::Name && (name.empty() || expr->name.segments.back().name == name) &&
                 c_name_answer(_program, *_at.module, expr->name) == CAnswer::Unknown;
    for_children(*expr, [&](const Expr *child) { found = found || holds_undeclared(child, name); });

    return found;
}

/** The type of a name from its resolved binding: Cove, local or C header (spec 2.4); unknown for anything else. */
const SemType *Checker::name_type(NamePath &path) {
    note_static_use(path);

    if (const Symbol *sym = path.to.sym()) {
        switch (sym->kind) {
        case SymbolKind::Variable: {
            const SemType *type = decl_type(sym->decl);
            const Type &written = *sym->decl->type;
            bool other = written.kind == TypeKind::Array && written.array_size == nullptr && sym->module != _at.module;

            // Another module's header has no length to give, where Cove could not count the items.
            return other && type->untold_length ? _types.with_quals(_types.array_of(type->base), type->quals) : type;
        }
        case SymbolKind::Function:
            warn_unseen_paste(path);

            return sym->is_generic() ? generic_function_type(path) : decl_type(sym->decl);
        case SymbolKind::EnumConstant:
            return enumerator_type(*sym->enumerator);
        case SymbolKind::Typedef:
        case SymbolKind::Tag:
            return _types.unknown();
        case SymbolKind::Trait:
            // A `Tr::m` that is called never gets here: trait_call_type types its callee.
            error(path.loc(), "'" + path.spelling() + "' must be called, with the receiver as its first argument (spec 3.4)");

            return _types.unknown();
        }
    }

    if (path.to.decl() != nullptr) {
        return decl_type(path.to.decl());
    }

    if (path.to.param() != nullptr) {
        return param_type(*path.to.param());
    }

    if (path.to.enumerator() != nullptr) {
        return enumerator_type(*path.to.enumerator());
    }

    return c_name_type(path);
}

/**
 * The type of `expr`, a name, as name_type gives it; for an object-like macro its batch probe gave no type, which
 * c_name_type asks libclang about where it is used, that answer too, kept on the name (ExprDetails::macro_answer) for
 * the index's effects.
 */
const SemType *Checker::used_name_type(Expr *expr) {
    const Symbol *sym = expr->name.to.sym();
    const Decl *decl = sym != nullptr ? sym->decl : expr->name.to.decl();

    if (decl != nullptr && decl->type->kind == TypeKind::Inferred && _decls_in_progress.count(decl) > 0) {
        // In a macro's argument, the expansion may declare the name itself, or not read it.
        if (expr->in_expansion) {
            return _types.untold("a macro decides whether this '" + decl->name.name +
                                 "' is the variable, whose type is not known yet");
        }

        error(expr->loc, "'" + expr->name.spelling() + "' has no type yet: 'auto' takes it from the initializer of '" +
                             decl->name.name + "', which needs it here (C23 6.7.10)");
    }

    const CName *c = expr->name.to.c_name();
    bool asked = c != nullptr && c->kind == CKind::Macro && !c->function_like && !c->names_type && is_unknown(c->type);
    const SemType *type = name_type(expr->name);

    if (asked) {
        keep_answer(expr, *macro_value(expr->name), {});
    }


    return type;
}

/**
 * The type of a name C gives, `path`, as a value or a type: its C declaration's, or why Cove cannot tell it (spec 2.4):
 * an object-like macro that C reads as no expression, with libclang's error there (macro_value); a name only the C
 * compiler knows or of which it cannot tell, by the C-name probe's answer; a name Cove leaves to it unasked. A clang
 * builtin used as a value anywhere but as a call's callee (call_of) or in a function-like macro's argument is an error,
 * as C rejects it; one used as a type does not get here (lower_named). The silent unknown where resolution, the probe
 * or that error reported a problem.
 */
const SemType *Checker::c_name_type(const NamePath &path) {
    const CName *c = path.to.c_name();
    const std::string &name = path.segments.back().name;

    if (c != nullptr) {
        const SemType *type = c_value_type(path);
        bool untyped = c->kind == CKind::Macro && !c->function_like && !c->names_type && is_unknown(type) &&
                       type->reason.empty();

        // Typed where it is used, as its batch probe after the headers may fail where the use does not.
        const MacroAnswer *answer = untyped ? macro_value(path) : nullptr;

        if (answer == nullptr || answer->value != nullptr) {
            return answer != nullptr ? answer->value : type;
        }

        return _types.untold(answer->problem.empty()
                                 ? "libclang gives no type for the expansion of '" + name + "' here"
                                 : "libclang reports \"" + answer->problem + "\" for the expansion of '" + name + "' here");
    }

    if (path.left_to_c) {
        return _types.untold("'" + name + "' starts with '__', a name C reserves, which Cove leaves to the C compiler " +
                             "unless an 'import c' line of the module lists it (C23 7.1.3)");
    }

    // Unknown is the silent unknown: report_names reports it as not declared.
    CAnswer answer = c_name_answer(_program, *_at.module, path).value_or(CAnswer::Unknown);

    // C takes a builtin only as a callee; a macro's argument stands where the macro puts it (spec 2.4).
    if (answer == CAnswer::Builtin && call_of(path) == nullptr && _at.macro_argument == nullptr) {
        error(path.loc(), "'" + name + "' is a clang builtin, which must be called (spec 2.4)");

        return _types.unknown();
    }

    // report_names warns where the compiler cannot tell, so a use does not warn again.
    return (answer == CAnswer::Known || answer == CAnswer::Builtin)
               ? _types.untold("only the C compiler knows '" + name + "', which Cove passes to it as written")
           : answer == CAnswer::CannotTell
               ? _types.reported(_types.untold("Cove cannot tell whether '" + name + "' is declared: " +
                                               UNPARSED_FLAGS))
               : _types.unknown();
}

/** `_at.called_by` if `path` is its callee, parentheses aside, as C reads `(f)(x)` as `f(x)`; null for another use. */
const Expr *Checker::call_of(const NamePath &path) const {
    return _at.called_by != nullptr && &strip_parens(_at.called_by->lhs)->name == &path ? _at.called_by : nullptr;
}

/**
 * The type of the generic function `path.sym` with its type arguments, a generic impl's before its own, each list with
 * the defaults it leaves out: its declared type with each parameter replaced (spec 8.2, 8.3, 8.6); unknown after an
 * error. Resolution has checked their counts. Its own arguments are written, or, for a call's callee (call_of),
 * inferred from the call's arguments (spec 8.3).
 */
const SemType *Checker::generic_function_type(NamePath &path) {
    const Symbol &function = *path.to.sym();
    const Expr *call = call_of(path);
    check_type_args(path.rare->head_type_args);
    check_type_args(path.type_args);
    // A generic struct's defaults fill the arguments before `::`; a family impl's one comes from its type (spec 8.6).
    const Symbol *owner = function.impl != nullptr ? function.impl->type : nullptr;
    const Symbol *head = owner != nullptr && owner->is_generic() ? owner : nullptr;
    std::vector<const SemType *> heads = path.rare->head_type_arg_types;
    bool heads_usable = lower_type_args(path.rare->head_type_args, heads) &&
                        (head == nullptr || fill_type_defaults(*head, heads, _types));
    path.rare.set(&NameDetails::head_type_arg_types, heads);
    bool own_usable = false;

    // The impl's parameters its bounds decide follow the struct's, as the instance gives them (spec 8.6).
    if (heads_usable && head != nullptr && heads.size() == head->type_params()->size()) {
        const SemType *instance = owner_instance(_types, *head, heads);
        std::optional<std::vector<const SemType *>> decided =
            impl_arguments(_impls, _types, *function.impl, instance);

        if (!decided.has_value()) {
            report_undecided_parameter(*function.impl, instance, path.loc(), impl_function_spelling(function));

            return _types.unknown();
        }

        heads = std::move(*decided);
        path.rare.set(&NameDetails::head_type_arg_types, heads);
    }

    if (!path.type_args.empty() || function.type_params() == nullptr) {
        own_usable = lower_type_args(path.type_args, path.type_arg_types.edit()) &&
                     fill_type_defaults(function, path.type_arg_types.edit(), _types);
    } else if (heads_usable && call != nullptr) {
        // Inferred for a callee; any other use without the list stays unknown, as resolution reported it.
        const SemType *open = _types.substitute(decl_type(function.decl), bind_function_type_args(function, heads));
        own_usable = infer_type_args(*call, open, *function.type_params(), *declaration_of(&function),
                                     path.type_arg_types.edit());
    }

    if (!own_usable || !heads_usable) {
        return _types.unknown();
    }

    heads.insert(heads.end(), path.type_arg_types.begin(), path.type_arg_types.end());
    check_function_bounds(function, heads, path.loc());

    return _types.substitute(decl_type(function.decl), bind_function_type_args(function, heads));
}

/**
 * The type of an integer literal (C23 6.4.4.2): the first of `int`, `unsigned int`, `long`, `unsigned long`, `long
 * long` and `unsigned long long` that holds its value, skipping those of lower rank than its `l` or `ll` suffix, the
 * signed ones for a `u` suffix, and the unsigned ones for a decimal literal without `u`; a `bitint` literal's least
 * width. Unknown, with the reason, for one no standard type holds, whose type the implementation chooses, and a
 * `bitint` literal beyond 64 bits.
 */
const SemType *Checker::integer_literal_type(std::string_view text) {
    std::string lower = lowercase(text);
    std::optional<uint64_t> value = integer_literal_value(text);

    // `5wb` is `_BitInt(N)` with the least N of at least 2 that holds the value, `5uwb` `unsigned _BitInt(N)` with N
    // at least 1 (C23 6.4.4.2).
    if (lower.find("wb") != std::string::npos) {
        bool is_unsigned = lower.find('u') != std::string::npos;
        auto width = static_cast<uint32_t>(std::bit_width(value.value_or(0)));

        return value.has_value() ? _types.bit_int(is_unsigned, is_unsigned ? std::max(width, 1U) : std::max(width + 1, 2U))
                                 : _types.untold("Cove does not evaluate '" + std::string(text) +
                                                 "', a bitint literal beyond 64 bits");
    }

    size_t end = lower.size();
    size_t longs = 0;
    bool is_unsigned = false;

    while (end > 0 && (lower[end - 1] == 'u' || lower[end - 1] == 'l')) {
        longs += lower[end - 1] == 'l' ? 1 : 0;
        is_unsigned = is_unsigned || lower[end - 1] == 'u';
        end--;
    }

    constexpr std::array<BuiltinKind, 6> CANDIDATES = {
        BuiltinKind::Int,  BuiltinKind::UnsignedInt,  BuiltinKind::Long,
        BuiltinKind::UnsignedLong, BuiltinKind::LongLong, BuiltinKind::UnsignedLongLong,
    };
    bool decimal = lower.size() < 2 || lower[0] != '0';

    // CANDIDATES holds two types per rank, so a suffix of `longs` l's starts at 2 * longs.
    for (size_t i = 2 * longs; i < CANDIDATES.size(); i++) {
        const SemType *type = _types.builtin(CANDIDATES.at(i));
        bool kind_allowed = is_unsigned_builtin(CANDIDATES.at(i)) ? is_unsigned || !decimal : !is_unsigned;

        if (value.has_value() && kind_allowed && holds_integer(type, static_cast<WideInt>(*value))) {
            return type;
        }
    }

    return _types.untold("the implementation chooses the type of '" + std::string(text) + "', which no standard " +
                         (decimal && !is_unsigned ? "signed " : "") + "type holds (C23 6.4.4.2)");
}

/**
 * The type of a character constant with a prefix, `u'a'`, `U'a'` or `L'a'` (C23 6.4.4.5): the one libclang gives
 * `<prefix>'\0'` in the module's C file, `char16_t`, `char32_t` or `wchar_t` as the target has them, asked once per
 * prefix and module.
 */
const SemType *Checker::prefixed_character_type(std::string_view text) {
    std::string prefix(text.substr(0, text.find('\'')));
    const SemType *&type = _prefixed_types[{_at.module, prefix}];

    if (type == nullptr) {
        const MacroAnswer &answer = _program.c_reader->ask(*_at.module, value_question(prefix + "'\\0'"));
        type = answer.value != nullptr ? answer.value
                                       : _types.untold("libclang reports \"" + answer.problem + "\" for the type of " + prefix +
                                                       "'\\0'");
    }

    return type;
}

/** The type of a floating literal from its suffix, `f`, `l` or none (spec 7.1). */
const SemType *Checker::float_literal_type(std::string_view text) {
    std::string lower = lowercase(text);

    if (lower.ends_with("f")) {
        return _types.builtin(BuiltinKind::Float);
    }

    return _types.builtin(lower.ends_with("l") ? BuiltinKind::LongDouble : BuiltinKind::Double);
}

/** The type of a prefix operator's result. */
const SemType *Checker::unary_type(Expr *expr) {
    const std::string op(expr->op);
    const SemType *operand = op == "&" ? check_unread(expr->lhs) : check_expr(expr->lhs);

    if (op != "&" && reject_type_parameter(operand, nullptr, expr->loc, "'" + op + "'")) {
        return _types.unknown();
    }

    if (op == "&" && !reject_lane_group_operation(expr->lhs, op) &&
        reject_unaddressable(expr->lhs, op, expr->loc)) {
        return _types.unknown();
    }

    if (op == "&") {
        return _types.pointer_to(expr->lhs->kind == ExprKind::Chain ? expr->lhs->lhs->sem : operand);  // spec 4.4
    }

    if ((op == "++" || op == "--") && check_written(expr->lhs, op, "C23 6.5.4.1", expr->loc)) {
        return _types.unknown();
    }

    const SemType *type = operands_type(OperatorForm::Prefix, op, expr->lhs, nullptr, expr->loc);

    if (type != nullptr && operand->kind == SemKind::Matrix) {
        hold_matrix_operand(expr, expr->lhs, VALUE_TEMPORARY, nullptr);
    }

    return type != nullptr ? type : _types.unknown();
}

/**
 * Report `op`, an assignment, `&`, `++` or `--`, on `operand` when it is or names lanes of a swizzle of several lanes,
 * which is a new vector, not an lvalue (spec 7.11), or names a sub-slice, a new slice (7.14). True after an error.
 */
bool Checker::reject_lane_group_operation(const Expr *operand, const std::string &op) {
    const Expr *group = lane_group_of(operand);
    const Expr *slice = strip_parens(operand);

    while (slice->kind == ExprKind::Member && slice->op == "." && slice->auto_derefs == 0) {
        slice = strip_parens(slice->lhs);
    }

    if (slice->rare->converted_from != nullptr) {
        error(operand->loc, "'" + op + "' needs an lvalue, but '[a:b]' makes a new slice (spec 7.14)");

        return true;
    }

    if (group != nullptr) {
        error(group->access->member.loc, "'" + op + "' needs an lvalue, but '." + group->access->member.name +
                                             "' reads its lanes into a new vector (spec 7.11)");
    }

    return group != nullptr;
}

/**
 * The type of a binary operator's result; comparisons and logical operators give `int`. An operator trait's operator on
 * a `T` or with a struct operand is an impl call (spec 8.8), an operator with a vector operand works lane by lane
 * (7.11), and one with a matrix operand is a product or works column by column (7.17).
 */
const SemType *Checker::binary_type(Expr *expr) {
    const SemType *lhs = check_expr(expr->lhs);
    const SemType *rhs = check_expr(expr->rhs);
    const std::string op(expr->op);
    const OperatorTrait *entry = find_operator(op);
    const SemType *left = _types.without_quals(lhs);
    const SemType *right = _types.without_quals(rhs);

    // An operator trait's operator on a `T` without the bound ops::Float, which follows C's rules, or with a struct
    // operand (spec 8.8).
    auto opaque = [](const SemType *side) { return side->kind == SemKind::Param && !is_float_param(side); };

    if (entry != nullptr && (opaque(left) || opaque(right))) {
        return bounded_operator_type(expr, *entry, left, right);
    }

    const SemType *self = entry != nullptr ? operator_struct(left, right) : nullptr;

    if (self != nullptr) {
        const SemType *type = two_type_operator(expr, *entry, self);

        return type != nullptr ? type : struct_operator_type(expr, *entry, self);
    }

    if (reject_type_parameter(lhs, rhs, expr->loc, "'" + op + "'")) {
        return _types.unknown();
    }

    if (left->kind == SemKind::Matrix || right->kind == SemKind::Matrix) {
        return matrix_operator_type(expr, left, right);
    }

    bool lanes = (left->kind == SemKind::Vector || right->kind == SemKind::Vector) && op != "&&" && op != "||";

    if (!lanes) {
        convert_to_float_param(expr->lhs, expr->rhs, expr->loc);
    }

    const SemType *type = operands_type(OperatorForm::Binary, op, expr->lhs, expr->rhs, expr->loc);

    if (type == nullptr) {
        return _types.unknown();
    }

    return lanes ? vector_operator_type(expr, left, right) : type;
}

/** The end of an error about the number `value`, which an operator does not convert to `to`: why, and the cast. */
std::string Checker::needs_cast(const Expr *value, const SemType *to) {
    const SemType *type = integer_type_of(_types.without_quals(value->sem));
    std::string why = holds_param(type) ? ", as a type parameter converts only to and from itself"
                                        : ", as its value may change";

    return " by itself" + (holds_every_value(to, type) ? "" : why) + "; a cast converts it" +
           cast_example(value, source_type(_program, *_at.module, to));
}

/**
 * The type of a binary operator with a vector operand, `left` and `right` without qualifiers (spec 7.11): the vector's,
 * a scalar operand broadcast after converting to the lane type, which it must do by itself, but in a shift (fits_lanes,
 * else clang's word); for an ordering comparison the lane mask; for `==` and `!=` a `bool`, the mask held in a
 * temporary to reduce. Two vectors must have one lane count and, but for a shift, one lane type (same_lanes), also for a
 * compound assignment such as `+=`, and a vector of `T` lanes compares with no other operator, as no mask of `T` has a
 * name.
 */
const SemType *Checker::vector_operator_type(Expr *expr, const SemType *left, const SemType *right) {
    const std::string op(expr->op);
    const SemType *vector = left->kind == SemKind::Vector && !right->ext ? left : right;  // `ext` with one that is
    bool both = left->kind == SemKind::Vector && right->kind == SemKind::Vector;
    bool compares = op == "==" || op == "!=" || op == "<" || op == "<=" || op == ">" || op == ">=";
    bool shifts = op.starts_with("<<") || op.starts_with(">>");

    if (both && left->lanes != right->lanes) {
        if (const SemType *read = as_c_reads()) {
            return read;
        }

        error(expr->loc, "'" + op + "' needs vectors of one lane count, but has '" + describe_type(left) + "' and '" +
                             describe_type(right) + "' (spec 7.11)");

        return _types.unknown();
    }

    if (both && (holds_param(left) || holds_param(right))) {
        check_type_parameter_conversion(left, right, expr->loc);
    } else if (!both) {
        Expr *scalar = left->kind == SemKind::Vector ? expr->rhs : expr->lhs;
        const SemType *type = _types.without_quals(scalar->sem);
        convert_value(scalar, vector->base, expr->loc);

        if (!shifts && is_arithmetic(type) && !holds_param(vector) && !fits_lanes(scalar, vector->base) &&
            as_c_reads(nullptr, "a scalar") == nullptr) {
            error(expr->loc, "'" + op + "' does not convert the '" + describe_type(type) + "' to the lane type of '" +
                                 describe_type(vector) + "'" + needs_cast(scalar, vector->base) + " (spec 7.11)");

            return _types.unknown();
        }
    }

    // A shift's counts need lanes of the value's width, of either sign, which clang checks.
    if (both && !shifts && !same_lanes(left->base, right->base)) {
        if (const SemType *read = as_c_reads(nullptr, "lanes")) {
            return read;
        }

        error(expr->loc, "'" + op + "' needs vectors of one lane type, but has '" + describe_type(left) + "' and '" +
                             describe_type(right) + "'; " + lanes_advice(right, left) + " (spec 7.11)");

        return _types.unknown();
    }

    if (compares && vector->base->kind == SemKind::Param) {
        error(expr->loc, "'" + op + "' on '" + describe_type(vector) + "' needs a lane mask, of 'int' lanes in the " +
                             "copy for 'float' and 'long' lanes in the copy for 'double', which a generic body " +
                             "cannot name; compare the lanes one by one (spec 7.11, 8.4)");

        return _types.unknown();
    }

    if (op == "==" || op == "!=") {
        hold_temporary(expr, VALUE_TEMPORARY, _types.lane_mask(vector));

        return _types.builtin(BuiltinKind::Bool);
    }

    bool ordering = op == "<" || op == "<=" || op == ">" || op == ">=";

    return ordering ? _types.lane_mask(vector) : vector;
}

/**
 * The type of a binary operator with a matrix operand, `left` and `right` without qualifiers (spec 7.17): `*` of a
 * matrix by a matrix or vector is the product, of a vector by a matrix GLSL's row-vector product, `+` and `-` between
 * two matrices of one type and the four arithmetic operators between a matrix and a scalar work element by element.
 * Every operand read more than once is held, and a product C computes at run time is marked `Expr::pairable`.
 */
const SemType *Checker::matrix_operator_type(Expr *expr, const SemType *left, const SemType *right) {
    const std::string op(expr->op);
    const SemType *matrix = left->kind == SemKind::Matrix ? left : right;
    const SemType *other = matrix == left ? right : left;
    const SemType *element = matrix->base->base;
    bool scalar = (is_arithmetic(other) && !is_complex(other)) || is_unknown(other);
    bool arithmetic = op == "+" || op == "-" || op == "*" || op == "/";
    // Types are interned, so `==` compares them: a product's right column or vector has a lane per left column.
    const SemType *across = _types.vector(element, matrix->lanes);
    bool by_matrix = matrix == left && right->kind == SemKind::Matrix && right->base == across;
    bool by_vector = matrix == left && right->plain == across;
    bool by_row = matrix == right && left->plain == right->base;
    const SemType *result = op == "*" && by_matrix                     ? _types.matrix(left->base, right->lanes)
                            : op == "*" && by_vector                   ? left->base
                            : op == "*" && by_row                      ? _types.vector(element, right->lanes)
                            : (op == "+" || op == "-") && left == right ? left
                            : arithmetic && scalar                     ? matrix
                                                                       : nullptr;

    if (result == nullptr) {
        error(expr->loc, "'" + op + "' does not take '" + describe_type(left) + "' and '" + describe_type(right) +
                             "': a matrix takes '*' by a matrix of its element type with as many rows, or a vector " +
                             "of it with as many lanes, as it has columns, '*' after a vector of its element type " +
                             "with as many lanes as it has rows, '+' and '-' with a matrix of its type, and '+', " +
                             "'-', '*' and '/' with a scalar (spec 7.17)");

        return _types.unknown();
    }

    if (other->kind != SemKind::Matrix && other->kind != SemKind::Vector) {
        convert_value(matrix == left ? expr->rhs : expr->lhs, element, expr->loc);
    }

    hold_matrix_operand(expr, expr->lhs, VALUE_TEMPORARY, element);
    hold_matrix_operand(expr, expr->rhs, ADDRESS_TEMPORARY, element);

    // C wants a constant at file scope and in a static, thread_local or constexpr initializer, which a pairing union's
    // read is not.
    uint8_t constant_storage = STORAGE_STATIC | STORAGE_THREAD_LOCAL | STORAGE_CONSTEXPR;
    const DeclGroup *group = _at.statement != nullptr ? _at.statement->decl : nullptr;
    bool wants_constant = _at.statement == nullptr || (group != nullptr && (group->storage & constant_storage) != 0);
    expr->pairable = op == "*" && (by_matrix || by_vector) && !wants_constant;

    return result;
}

/**
 * Hold `operand` of the matrix operation `expr` in its temporary at `level` (spec 7.17): a scalar always, as `element`,
 * which converts it; a matrix or vector unless it names a variable that is not volatile, which is read directly.
 */
void Checker::hold_matrix_operand(Expr *expr, const Expr *operand, VectorTemporary level, const SemType *element) {
    const SemType *type = _types.without_quals(operand->sem);
    bool scalar = type->kind != SemKind::Matrix && type->kind != SemKind::Vector;

    if (scalar || !names_variable(operand) || (operand->sem->quals & QUAL_VOLATILE) != 0) {
        hold_temporary(expr, level, scalar ? element : type);
    }
}

/** The type of `cond ? lhs : rhs`. */
const SemType *Checker::conditional_type(Expr *expr) {
    check_condition(expr->cond, "?:");
    check_expr(expr->lhs);
    check_expr(expr->rhs);

    // clang picks lane by lane, and pairs branches that C's other `?:` does not (spec 7.11).
    if (expr->cond->sem->kind == SemKind::Vector) {
        return expr->lhs->sem->kind == SemKind::Vector && same_type(expr->lhs->sem, expr->rhs->sem)
                   ? (expr->rhs->sem->ext ? expr->rhs->sem : expr->lhs->sem)
                   : _types.untold("the condition of this '?:' is a vector, which picks its lanes one by one");
    }

    bool slice = has_slice_branch(expr);

    // A literal beside a `Str` waits for a `Str` target, which types the `?:` again (convert_to_item), a slice branch
    // for a slice target (spec 7.14); settle_conditionals settles a `?:` that gets none.
    if (slice || literal_beside_str(expr->lhs, expr->rhs)) {
        _at.waiting_conditionals.push_back(expr);
    }

    if (slice) {
        const SemType *common = common_slice(expr->lhs->sem, expr->rhs->sem);

        return common != nullptr ? common : _types.reported(_types.untold("a branch of this '?:' is a slice"));
    }

    return branches_type(expr->lhs, expr->rhs, expr->loc, "'?:'");
}

/** True if one of the checked branches `a` and `b` of a `?:` is a string literal that converts to the other's `Str`. */
bool Checker::literal_beside_str(const Expr *a, const Expr *b) {
    return (converts_to_str(a) && is_std_str(_types.decayed(b->sem))) ||
           (converts_to_str(b) && is_std_str(_types.decayed(a->sem)));
}

/**
 * Settle each `?:` of the group checked last that no target met, front to back: convert one with a slice branch to the
 * slice common_slice gives, with the `?:`s in its branches, which are not settled again, or report C23 6.5.16's error
 * where it gives none (spec 7.14); report a string literal beside a `Str` that no `Str` target converted, which C23
 * 6.5.16 does not allow beside a structure (spec 7.7).
 */
void Checker::settle_conditionals() {
    std::vector<const Expr *> inside;

    for (const Expr *expr : _at.waiting_conditionals) {
        if (common_slice(expr->lhs->sem, expr->rhs->sem) != nullptr) {
            inside.insert(inside.end(), {strip_parens(expr->lhs), strip_parens(expr->rhs)});
        }
    }

    for (Expr *expr : std::exchange(_at.waiting_conditionals, {})) {
        const SemType *common = common_slice(expr->lhs->sem, expr->rhs->sem);

        if (common != nullptr && std::ranges::count(inside, expr) == 0) {
            convert_to_item(expr, common);
        } else if (common == nullptr && has_slice_branch(expr)) {
            branches_type(expr->lhs, expr->rhs, expr->loc, "'?:'");
        } else if (literal_beside_str(expr->lhs, expr->rhs)) {
            error(expr->loc, "a string literal beside a 'Str' in '?:' converts to 'Str' only where the '?:' is "
                             "converted to 'Str', as an initializer, argument, return value or right operand of '='; "
                             "convert it there, or declare a 'Str' with the literal and use that (spec 7.7)");
        }
    }
}

/**
 * The type of `?:` with the checked branches `a_expr` and `b_expr`, after decay, at `loc`, as C23 6.5.16 gives it; `??`
 * uses it too, `op` naming the operator (spec 4.1, 4.4, 8.4): an unknown branch's type; the usual arithmetic
 * conversions; the one type both have, for two compatible branches that are no pointers, which are an error else; a
 * string literal beside a `Str` waits for a `Str` target in `?:` and is an error in `??` (spec 7.7); a pointer beside
 * a null pointer constant; two pointers by pointer_branches_type. A pointer beside a value that is no null pointer
 * constant is an error, and one beside a value Cove cannot tell as one gives a type Cove cannot tell.
 */
const SemType *Checker::branches_type(Expr *a_expr, Expr *b_expr, const Loc &loc, const std::string &op) {
    bool converted = convert_to_float_param(a_expr, b_expr, loc);
    const SemType *a = _types.decayed(a_expr->sem);
    const SemType *b = _types.decayed(b_expr->sem);

    if (!converted && (holds_param(a) || holds_param(b))) {
        check_type_parameter_conversion(a, b, loc);
    }

    if (is_unknown(a) || is_unknown(b)) {
        return is_unknown(a) ? a : b;
    }

    if (is_arithmetic(a) && is_arithmetic(b)) {
        return _types.common_arithmetic(a, b);
    }

    if (!is_pointer(a) && !is_pointer(b)) {
        const SemType *left = _types.without_quals(a);
        const SemType *right = _types.without_quals(b);
        bool alike = left->kind == SemKind::Vector && right->kind == SemKind::Vector && left->lanes == right->lanes &&
                     same_lanes(left->base, right->base);  // `long` and `long long` lanes (spec 7.11)
        Compatibility compatibility = alike ? Compatibility::Yes : compatible(left, right);

        if (compatibility == Compatibility::Unknown) {
            return _types.untold("whether '" + describe_type(left) + "' and '" + describe_type(right) + "' are " +
                                 "compatible decides the type of this " + op + ", and Cove cannot tell it");
        }

        // A type parameter beside another type is the conversion error of spec 8.4, reported above.
        if (compatibility == Compatibility::No && left->kind != SemKind::Param && right->kind != SemKind::Param) {
            return refuse_branches(a_expr, b_expr, loc,
                                   "the branches of this " + op + " have the types '" + describe_type(left) +
                                       "' and '" + describe_type(right) + "', which C23 6.5.16 does not allow together");
        }

        return compatibility != Compatibility::Yes ? _types.unknown() : right->ext ? right : left;
    }

    // A string literal beside a `Str` converts where a `Str` is its target, which types the `?:` again then; where
    // none is, settle_conditionals reports it (spec 7.7).
    if (literal_beside_str(a_expr, b_expr) && op != "'?:'") {
        error(loc, "a string literal beside a 'Str' in " + op + " does not convert to 'Str'; declare a 'Str' with the "
                       "literal and use that (spec 7.7)");

        return _types.unknown();
    }

    if (literal_beside_str(a_expr, b_expr)) {
        return _types.reported(_types.untold("a string literal beside a 'Str' converts only where the '?:' has a "
                                             "'Str' target"));
    }

    std::optional<bool> a_null = null_pointer_constant(a_expr);
    std::optional<bool> b_null = null_pointer_constant(b_expr);

    if (is_pointer(a) && is_pointer(b) && a_null == false && b_null == false) {
        return pointer_branches_type(a_expr, b_expr, loc, op);
    }

    // A pointer beside a null pointer constant has its type; beside a value Cove cannot tell as one, it cannot tell.
    if ((is_pointer(a) && b_null == true) || (is_pointer(b) && a_null == true)) {
        return is_pointer(a) && b_null == true ? a : b;
    }

    if ((is_pointer(a) && !b_null) || (is_pointer(b) && !a_null)) {
        return _types.untold("whether a branch of this " + op + " is a null pointer constant decides its type, and " +
                             "Cove cannot tell whether that branch is an integer constant expression of value 0");
    }

    const SemType *pointer = is_pointer(a) ? a : b;

    return refuse_branches(a_expr, b_expr, loc,
                           "a branch of this " + op + " is the pointer '" + describe_type(pointer) +
                               "' and the other has type '" + describe_type(pointer == a ? b : a) +
                               "', which is no null pointer constant (C23 6.5.16)");
}

/**
 * What C makes of the `?:` being checked, whose branches `a` and `b` do not go together as Cove reads them (as_c_reads);
 * else the unknown type after the error `problem` at `loc`. A branch of type `void` is one however a macro groups it,
 * and `??` and a `?:` typed again for its target are no operators C reads here.
 */
const SemType *Checker::refuse_branches(const Expr *a, const Expr *b, const Loc &loc, const std::string &problem) {
    bool checking = _at.checking != nullptr && _at.checking->expr->kind == ExprKind::Conditional &&
                    _at.checking->expr->lhs == a && !is_void(a->sem) && !is_void(b->sem);
    const SemType *read = checking ? as_c_reads(nullptr, "branches") : nullptr;

    if (read != nullptr) {
        return read;
    }

    error(loc, problem);
    note_element(a, loc, element_converts(pointed_element(a), b->sem));
    note_element(b, loc, element_converts(pointed_element(b), a->sem));

    return _types.unknown();
}

/**
 * The slice both branches of a `?:`, of types `a` and `b`, convert to when one is std::slice's `Slice` and the other an
 * array or a slice: of the slice's element, with the other's qualifiers but `_Atomic` too when the other has the same
 * element type, as C23 6.5.16 gives two pointers; null otherwise (spec 7.14).
 */
const SemType *Checker::common_slice(const SemType *a, const SemType *b) {
    if (a == nullptr || b == nullptr) {
        return nullptr;
    }

    const SemType *slice = slice_element(a) != nullptr ? a : b;
    const SemType *other = slice == a ? b : a;
    const SemType *element = slice_element(slice);
    const SemType *other_element = other->kind == SemKind::Array ? other->base : slice_element(other);

    if (element == nullptr || other_element == nullptr) {
        return nullptr;
    }

    uint8_t added = same_type(element, other_element) ? other_element->quals & ~QUAL_ATOMIC : 0;
    auto quals = static_cast<uint8_t>(element->quals | added);

    return _types.tag_type(_types.instance_tag(*slice->tag->sym, {_types.with_quals(element, quals)}));
}

/**
 * The type of `?:` with the branches `a_expr` and `b_expr`, pointers after decay (C23 6.5.16): `void *` beside a
 * pointer to `void`, else the first's when the pointees are compatible, each pointing to both pointees' qualifiers.
 * Pointers to incompatible types are an error; where Cove cannot tell whether they are compatible, the type is a
 * pointer to the pointee it cannot tell, or one it cannot tell.
 */
const SemType *Checker::pointer_branches_type(const Expr *a_expr, const Expr *b_expr, const Loc &loc,
                                              const std::string &op) {
    const SemType *a = _types.decayed(a_expr->sem);
    const SemType *b = _types.decayed(b_expr->sem);
    auto quals = static_cast<uint8_t>(a->base->quals | b->base->quals);

    if (is_void(a->base) || is_void(b->base)) {
        return _types.pointer_to(_types.with_quals(_types.builtin(BuiltinKind::Void), quals));
    }

    const SemType *left = _types.without_quals(a->base);
    const SemType *right = _types.without_quals(b->base);
    Compatibility compatibility = compatible(left, right);

    if (compatibility == Compatibility::No) {
        return refuse_branches(a_expr, b_expr, loc,
                               "the branches of this " + op + " point to the incompatible types '" +
                                   describe_type(left) + "' and '" + describe_type(right) + "' (C23 6.5.16)");
    }

    if (compatibility == Compatibility::Unknown && !is_unknown(left) && !is_unknown(right)) {
        return _types.untold("whether '" + describe_type(left) + "' and '" + describe_type(right) + "' are " +
                             "compatible decides the type of this " + op + ", and Cove cannot tell it");
    }

    return _types.pointer_to(_types.with_quals(is_unknown(right) ? b->base : a->base, quals));
}

/**
 * Whether `expr` is a null pointer constant (C23 6.3.2.3), parentheses aside: a value of type `nullptr_t`; a macro, or
 * a call of one, that libclang reads as one where it is used (macro_value, Expr::null_pointer); an integer constant
 * expression of value 0 that Cove evaluates, or one cast to `void *`. Nullopt where Cove cannot tell: an integer
 * expression it gives no value, which may yet be an integer constant expression (C23 6.6), as `sizeof(int) - 4`, and a
 * macro call whose stand-ins, never constants, took the place of operands that may be.
 */
std::optional<bool> Checker::null_pointer_constant(const Expr *expr) {
    expr = strip_parens(expr);
    const CName *c = expr->kind == ExprKind::Call ? expr->called->callee.c_name : expr->name.to.c_name();

    if (expr->sem->kind == SemKind::Nullptr || expr->null_pointer == NullAnswer::Yes) {
        return true;
    }

    if (expr->null_pointer != NullAnswer::NotAsked) {
        return expr->null_pointer == NullAnswer::No ? std::optional(false) : std::nullopt;
    }

    // A macro named as written is asked where it is used; a call libclang was not asked about cannot tell.
    if (c != nullptr && c->kind == CKind::Macro) {
        const MacroAnswer *answer = expr->kind == ExprKind::Name ? macro_value(expr->name) : nullptr;

        return answer != nullptr ? std::optional(answer->null_pointer) : std::nullopt;
    }

    // A size is an integer constant expression, 0 where has_size_zero says so.
    const SemType *sized = expr->kind == ExprKind::SizeofExpr   ? expr->lhs->sem
                           : expr->kind == ExprKind::SizeofType ? lower_type(expr->type)
                                                                : nullptr;

    if (sized != nullptr && !is_unknown(sized) && !holds_param(sized) && !sized->untold_length) {
        return has_size_zero(sized);
    }

    const SemType *to = expr->kind == ExprKind::Cast ? lower_type(expr->type) : nullptr;
    bool to_void = to != nullptr && to->kind == SemKind::Pointer && to->quals == 0 && is_void(to->base) &&
                   to->base->quals == 0;
    const Expr *operand = to_void ? expr->lhs : expr;
    ConstantValue value = constant_value(operand);
    bool integer = operand->sem != nullptr && is_integer(operand->sem) && (to == nullptr || to_void || is_integer(to));

    if (value.state == ConstantValue::State::Known || value.state == ConstantValue::State::Undefined || !integer) {
        return integer && value.state == ConstantValue::State::Known && value.value == 0;
    }

    return runtime_operand(operand) ? std::optional(false) : std::nullopt;
}

/**
 * True if `expr` has an operand no integer constant expression may have outside `sizeof` and `alignof` (C23 6.6): a
 * call, an assignment, `++`, `--`, a comma, or an object that is no `constexpr` one, which a header's `const` one may
 * be. With `folds`, one that clang folds in none: not a `const` variable or a call of a C function, `strlen("a")`.
 */
bool Checker::runtime_operand(const Expr *expr, bool folds) {
    if (expr == nullptr || expr->kind == ExprKind::SizeofExpr || expr->kind == ExprKind::SizeofType ||
        expr->kind == ExprKind::AlignofType) {
        return false;
    }

    const NamePath &name = expr->name;
    const Symbol *sym = name.to.sym();
    const CName *c = name.to.c_name();
    const Decl *decl = sym != nullptr && sym->kind == SymbolKind::Variable ? sym->decl : name.to.decl();
    bool object = expr->kind == ExprKind::Name &&
                  (name.to.param() != nullptr || (decl != nullptr && (decl->group->storage & STORAGE_CONSTEXPR) == 0 &&
                                                  !(folds && (expr->sem->quals & QUAL_CONST) != 0)) ||
                   (c != nullptr && c->kind == CKind::Variable && (expr->sem->quals & QUAL_CONST) == 0));
    bool call = expr->kind == ExprKind::Call && !(folds && expr->lhs->name.to.c_name() != nullptr);
    bool side_effect = call || expr->kind == ExprKind::Assign || expr->kind == ExprKind::Comma ||
                       expr->kind == ExprKind::PostIncDec ||
                       (expr->kind == ExprKind::Unary && (expr->op == "++" || expr->op == "--"));

    return object || side_effect || runtime_operand(expr->lhs, folds) || runtime_operand(expr->rhs, folds) ||
           runtime_operand(expr->cond, folds);
}

/**
 * Note that `expr`, a `?.` member, a `??` or a vector operation, needs temporaries before the statement being checked
 * (spec 7.4, 7.11).
 */
void Checker::note_temporary(const Expr *expr) {
    if (_at.statement != nullptr) {  // null only outside bodies, where the parser rejects `?.` and `??`
        _at.statement->temporaries.push_back(expr);
    }
}

/**
 * Record that `expr`, a vector operation or a bound's `compare`, stores a value of `type` in its temporary at `level`,
 * declared before the statement being checked (spec 7.11, 8.8); an error outside a function body, with no statement.
 */
void Checker::hold_temporary(Expr *expr, VectorTemporary level, const SemType *type) {
    if (_at.statement == nullptr) {
        error(expr->loc, "this vector or matrix operation stores a value in a temporary, so it is allowed only in a "
                         "function body (spec 7.11, 7.17)");

        return;
    }

    if (expr->rare->temporary_types.empty()) {
        note_temporary(expr);
    }

    std::vector<const SemType *> &types = expr->rare.edit().temporary_types;
    types.resize(std::max<size_t>(types.size(), level + 1));
    types[level] = type;
}

/**
 * For `?.`, check that the operand is a pointer and note the temporaries of the levels it tests (spec 4.4, 7.4). An
 * operand whose type Cove cannot see counts as one level, which the C compiler checks. False after an error.
 */
bool Checker::note_null_tests(Expr *member, const SemType *object) {
    if (!member->null_safe) {
        return true;
    }

    if (member->auto_derefs == 0 && !is_unknown(object)) {
        error(member->loc, "'?.' needs a pointer, but the operand has type '" + describe_type(object) +
                               "'; use '.' (spec 4.4)");

        return false;
    }

    member->auto_derefs = std::max(member->auto_derefs, 1);
    note_temporary(member);

    return true;
}

/**
 * The type of a chain, `p?.a.b` (spec 4.4): its value's. A value that is not a pointer is allowed only where the
 * parser marked any_chain_value: the left of `??`, the operand of `&`, or a value thrown away.
 */
const SemType *Checker::chain_type(Expr *chain) {
    const SemType *value = check_expr(chain->lhs);
    const SemType *decayed = _types.decayed(value);

    if (!chain->any_chain_value && !is_pointer(decayed) && !is_unknown(decayed)) {
        error(chain->loc, "this '?.' chain gives '" + describe_type(value) + "', which is not a pointer; add "
                          "'\?\? value' after it for a default, or '&' before it for its address (spec 4.4)");

        return _types.unknown();
    }

    if (!chain->any_chain_value) {
        note_unknown(decayed, "the chain's value stands where only a pointer may", chain->loc);
    }

    return value;
}

/**
 * The type of `a ?? b` (spec 4.4): `a ? a : b`'s. `a` must be a pointer, or a chain with a value; a pointer is stored
 * in a temporary and tested, while a chain's other values are left to the chain's tests.
 */
const SemType *Checker::coalesce_type(Expr *expr) {
    const SemType *left = check_expr(expr->lhs);
    check_expr(expr->rhs);
    bool chain = expr->lhs->kind == ExprKind::Chain;

    note_unknown(left, chain ? "'\?\?' tests only the chain, not its value" : "'\?\?' takes it for a pointer", expr->loc);
    bool reported = is_unknown(left) && !left->reason.empty();  // one cause, one warning: it keeps its reason

    bool refused = chain ? is_void(left) : !is_pointer(left) && !is_unknown(left);

    if (refused) {
        error(expr->loc, "'\?\?' needs a pointer on its left, or a '?.' chain that gives a value, but the left operand "
                         "has type '" + describe_type(left) + "' (spec 4.4)");
    }

    expr->tests_value = !chain || is_pointer(expr->lhs->lhs->sem);  // an array is never null

    if (expr->tests_value) {
        note_temporary(expr);
    }

    return refused    ? _types.unknown()
           : reported ? _types.reported(left)
                      : branches_type(expr->lhs, expr->rhs, expr->loc, "'\?\?'");
}

/** The type of `lhs, rhs`; the left value is thrown away, so it is checked for ignored results. */
const SemType *Checker::comma_type(Expr *expr) {
    check_expr(expr->lhs);
    warn_if_discarded(expr->lhs);

    return check_expr(expr->rhs);
}

/**
 * What a call of `lhs`, no method's or trait's name, calls, by what its name is bound to: for a function-like macro in
 * parentheses, which C does not expand before `)`, the declaration it hides (spec 2.4).
 */
static Callee named_callee(const Expr &lhs) {
    const Expr &named = *strip_parens(&lhs);
    const NamePath &name = named.name;
    const Symbol *sym = name.to.sym();
    const CName *c = name.to.c_name();
    bool hides = c != nullptr && c->function_like && &named != &lhs;

    if (named.kind != ExprKind::Name || name.to.is_local() || (sym != nullptr && sym->kind != SymbolKind::Function)) {
        return {};
    }

    return sym == nullptr ? Callee{.kind = Callee::Kind::C, .c_name = hides ? name.rare->c_hidden : c}
                          : Callee{.kind = Callee::Kind::Function, .sym = sym, .declaration = declaration_of(sym)};
}

/**
 * The return type of a call: a method call, `Tr::m(p)`, or a call through a function or pointer to function, whose name
 * may stand in parentheses.
 */
const SemType *Checker::call_type(Expr *expr) {
    Expr *named = strip_parens(expr->lhs);

    if (named->kind == ExprKind::Member) {
        return member_call_type(expr, named);
    }

    const Symbol *sym = named->kind == ExprKind::Name ? named->name.to.sym() : nullptr;

    // `(Tr::m)(p)` is `Tr::m(p)`, which prints the impl function's C name: its parentheses go (spec 3.4).
    if (sym != nullptr && sym->kind == SymbolKind::Trait) {
        expr->lhs = named;

        return trait_call_type(expr);
    }

    // A generic callee without its type arguments infers them from this call's arguments (spec 8.3).
    const SemType *callee_type = nullptr;

    {
        Scoped call(_at.called_by, expr);
        callee_type = check_expr(expr->lhs);
    }

    const Callee &callee = expr->called.edit().callee = named_callee(*expr->lhs);
    const CName *macro = callee.c_name;

    // A local or parameter prints as written, so a function-like macro of the module's C file replaces its call, which
    // the parser read as the macro's: its arguments are checked by their roles, and it calls no local (spec 2.4).
    const Ident *local = expr->lhs->kind == ExprKind::Name && named->name.to.is_local() ? &named->name.segments[0]
                                                                                        : nullptr;
    const CName *replacing = local != nullptr ? c_meaning(*_at.module, local->name).expands(true) : nullptr;
    bool replaced = replacing != nullptr && replacing->function_like;

    if (replaced) {
        error(local->loc, macro_collision_message("'" + local->name + "'", *replacing, true));
        macro = replacing;
    }

    // Last the arguments that read a name the call declares, whose type a question without them tells (spec 2.4).
    std::vector<Expr *> args = expr->args;
    auto own = std::ranges::stable_partition(args, [](const Expr *arg) { return !arg->reads_declared; }).begin();

    // A macro's argument C looks nothing up in, a member name and an unknown type name have no type (spec 2.4).
    for (Expr *arg : args) {
        if (own != args.end() && arg == *own) {
            macro_call_type(expr, true);
        }

        MacroRole::Kind role = arg->macro_role.kind;

        // Nothing that nothing declares is a macro.
        bool undeclared = role == MacroRole::Unknown &&
                          c_name_answer(_program, *_at.module, named->name) == CAnswer::Unknown;

        if (role == MacroRole::Value || undeclared || (role == MacroRole::Type && arg->kind != ExprKind::Name)) {
            Scoped passed(_at.macro_argument, macro != nullptr && macro->function_like ? arg : nullptr);
            check_expr(arg);
        }
    }

    if (replaced) {
        return _types.unknown();
    }

    // A function-like macro's call has the type C gives it, unless it is a statement, whose value nothing uses: its
    // question then only reads what its expansion references.
    auto by_role = [](const Expr *arg) { return arg->macro_role.kind != MacroRole::Value; };
    bool roles = std::ranges::any_of(expr->args, by_role);

    bool split = macro != nullptr && ((macro->function_like && expr->preprocessor_split) || macro->shape_unknown);

    if ((split || roles) && !check_macro_call(expr)) {
        return _types.unknown();
    }

    if (macro != nullptr && macro->function_like) {
        const CName *hidden = named->name.rare->c_hidden;

        // A macro that implements a C function, as a hardened build's `printf`, takes its format too (spec 7.6). One
        // whose `...` starts elsewhere than at the format passes other arguments on.
        if (hidden != nullptr && hidden->type->kind == SemKind::Function && macro->variadic &&
            macro->params + 1U == hidden->type->params.size()) {
            note_format(expr, *hidden->type, 0, nullptr);
        }

        return macro_call_type(expr, is_statement(expr));
    }

    // The builtin's result has the type its second argument names, which no declaration says (spec 7.11).
    if (named->kind == ExprKind::Name && named->name.segments.back().name == "__builtin_convertvector" &&
        args.size() == 2 && args[1]->kind == ExprKind::TypeArg) {
        return lower_type(args[1]->type);
    }

    check_call_arguments(expr, callee_type, 0, callee.declaration);

    return function_result(callee_type);
}

/** The result type of calling something of type `callee`: a function or pointer to function; unknown otherwise. */
const SemType *Checker::function_result(const SemType *callee) {
    const SemType *pointer = _types.decayed(callee);

    if (is_pointer(pointer) && pointer->base->kind == SemKind::Function) {
        return pointer->base->base;
    }

    return is_unknown(callee) ? callee : _types.unknown();
}

/**
 * Check a call whose last argument forwards a va_list, `say(fmt, ...args)`: its callee must be a Cove function defined
 * with a named variadic parameter, whose va_list variant the call then calls (spec 7.6).
 */
void Checker::check_forwarding(Expr *call) {
    if (!call->forwards_va) {
        return;
    }

    const Symbol *callee = call->called->callee.function();

    if (callee != nullptr && callee->definition != nullptr && callee->definition->has_va_param()) {
        return;
    }

    error(callee_ident(call).loc, "'...' forwards a va_list only to a Cove function defined with a named variadic "
                                  "parameter, such as 'int log(const char *fmt, ...args)' (spec 7.6)");
}

/**
 * Convert `expr`, parentheses aside, to `target`, a language item: a string literal of `char` to std::string's `Str`
 * (converts_to_str, spec 7.7), an array or `Slice<T>` to std::slice's `Slice` (converts_to_slice, spec 7.14), a number
 * literal to a type parameter bounded by `ops::Float` (spec 8.4), or a `?:` whose branches may be either, each branch
 * converted to a slice by convert_value, which reports it; any other known target ends a slice `?:`'s wait
 * (end_slice_wait). It records `Str`'s symbol or its type before for the emitter (ExprDetails::converted_from), and it
 * and each parenthesis, sign and `?:` around it take the item as their type.
 */
void Checker::convert_to_item(Expr *expr, const SemType *target) {
    const SemType *element = slice_element(target);
    bool to_float = is_float_param(target);

    // A target of a type Cove knows, `void` aside, ends a slice `?:`'s wait.
    bool ends_wait = element == nullptr && !is_unknown(target) && !is_void(target);

    if (expr == nullptr || (ends_wait && end_slice_wait(expr, target)) ||
        (!is_std_str(target) && element == nullptr && !to_float)) {
        return;
    }

    if (expr->kind == ExprKind::Paren) {
        convert_to_item(expr->lhs, target);
        expr->sem = expr->lhs->sem;
    } else if (expr->kind == ExprKind::Conditional && element != nullptr) {
        std::erase(_at.waiting_conditionals, expr);
        convert_value(expr->lhs, target, expr->lhs->loc);
        convert_value(expr->rhs, target, expr->rhs->loc);
        bool converted = same_type(expr->lhs->sem, target) && same_type(expr->rhs->sem, target);
        expr->sem = converted ? _types.without_quals(target) : _types.unknown();
    } else if (expr->kind == ExprKind::Conditional) {
        convert_to_item(expr->lhs, target);
        convert_to_item(expr->rhs, target);
        expr->sem = branches_type(expr->lhs, expr->rhs, expr->loc, "'?:'");
    } else if (expr->kind == ExprKind::StringLiteral && element == nullptr && converts_to_str(expr)) {
        expr->rare.edit().str_literal = target->tag->sym;
        expr->sem = _types.without_quals(target);
    } else if (element != nullptr && converts_to_slice(expr, element)) {
        const SemType *&before = expr->rare.edit().converted_from;
        before = before != nullptr ? before : expr->sem;  // `a[1:3]` stays
        expr->sem = _types.without_quals(target);
    } else if (const Expr *literal = to_float ? adoptable_literal(expr) : nullptr; literal != nullptr) {
        adopt_literal(expr, literal, target);
    }
}

/**
 * Give `literal`, the number literal `expr` is under parentheses and signs, and each of those around it, the type
 * `target`, a type parameter bounded by `ops::Float`, when `float` holds it: an integer exactly, a floating literal
 * finite, and nonzero unless it is zero; else report it, and they take a type Cove cannot tell (spec 8.4).
 */
void Checker::adopt_literal(Expr *expr, const Expr *literal, const SemType *target) {
    std::optional<uint64_t> value =
        literal->kind == ExprKind::IntLiteral ? integer_literal_value(literal->text) : std::nullopt;
    bool held = literal->kind == ExprKind::IntLiteral
                    ? value.has_value() && holds_integer(target, static_cast<WideInt>(*value))
                    : float_keeps_literal(literal->text);
    std::string name = describe_type(_types.without_quals(target));

    if (!held) {
        error(literal->loc, "the literal '" + std::string(literal->text) + "' cannot be a '" + name + "': '" + name +
                                "' may be 'float', " +
                                (literal->kind == ExprKind::IntLiteral ? "which does not hold it exactly"
                                                                       : "where it would be infinite or zero") +
                                " (spec 8.4)");
    }

    for (Expr *step = expr;; step = step->lhs) {
        step->sem = held ? _types.without_quals(target) : _types.unknown();

        if (step == literal) {
            break;
        }
    }
}

/**
 * Make `value`, checked, of a type with an impl of std::string's `AsStr` other than `Str`, the call `value.as_str()` of
 * that impl's function (make_view, spec 3.5, 7.7, 8.8). True if it made the view; any other value stays as it is.
 */
bool Checker::view_as_str(Expr *&value, const Loc &place) {
    const SemType *own = _types.without_quals(value->sem);
    const TraitFunctions *found =
        is_std_str(own) ? nullptr : find_std_functions(functions_of(_impls, own), "std::string", "AsStr");

    return found != nullptr && make_view(value, found, "as_str", "Str", place);
}

/**
 * How a value of type `type` gives a slice of its elements (spec 7.14): by its impl of std::slice's `AsSliceMut` where
 * the type is not `const` and either `writable` or without one of `AsSlice`, else by that; no functions for a type that
 * gives none.
 */
SliceView Checker::slice_view(const SemType *type, bool writable) {
    const SemType *own = _types.without_quals(type);
    const TypeFunctions &functions = functions_of(_impls, own);
    const TraitFunctions *read = find_std_functions(functions, "std::slice", "AsSlice");
    const TraitFunctions *mut = find_std_functions(functions, "std::slice", "AsSliceMut");
    bool changes = mut != nullptr && (type->quals & QUAL_CONST) == 0 && (writable || read == nullptr);
    const TraitFunctions *found = changes ? mut : read;
    auto args = found != nullptr ? implemented_arguments(_impls, _types, own, *found->impl->trait) : std::nullopt;

    if (!args.has_value()) {
        return {};
    }

    return {found, changes ? "as_slice_mut" : "as_slice", _types.with_quals(args->front(), changes ? 0 : QUAL_CONST)};
}

/**
 * Make `value`, checked, a container that gives a slice (slice_view) whose element type is that of the slice `target`
 * or gains qualifiers, and an lvalue if that slice is writable, the call `value.as_slice()` or `value.as_slice_mut()`
 * of its impl's function (make_view, spec 3.5, 7.14); any other value stays as it is.
 */
void Checker::view_as_slice(Expr *&value, const SemType *target, const Loc &place) {
    const SemType *element = slice_element(target);
    bool writable = (element->quals & QUAL_CONST) == 0;
    SliceView view = slice_view(value->sem, writable);

    if (adds_qualifiers(view.element, element) && (!writable || is_lvalue(value))) {
        make_view(value, view.functions, view.method, describe_type(_types.without_quals(target)), place);
    }
}

/**
 * Make `value`, checked, whose own form of std::ops' `key` is `form` but whose type is not, the call `value.key()`
 * (make_view, spec 7.7, 8.8): of its impl's function, or for a type parameter of its bound's. True if it made it; any
 * other value stays as it is.
 */
bool Checker::view_as_key(Expr *&value, const SemType *form, const Symbol &key, const Loc &place) {
    const SemType *own = _types.without_quals(value->sem);
    const SemType *wanted = _types.without_quals(form);
    std::optional<std::vector<const SemType *>> forms = implemented_arguments(_impls, _types, own, key);

    if (own == wanted || !forms.has_value() || *forms != std::vector{wanted}) {
        return false;
    }

    const TraitFunctions *found = own->kind == SemKind::Param ? nullptr : functions_of(_impls, own).implemented(key);

    return make_view(value, found, "key", describe_type(wanted), place);
}

/** The made `object.method`, its `Member` at `place`, where no name is written. */
Expr *Checker::made_member(Expr *object, const std::string &method, const Loc &place) {
    Expr *member = made_expr(ExprKind::Member, place);
    member->op = ".";
    member->lhs = object;
    member->access.edit().member = Ident{method, place};

    return member;
}

/** Report at `value`, which becomes a `form` by `found`'s `method`, an impl out of scope as a method's (spec 3.5). */
void Checker::check_view_scope(const Expr *value, const TraitFunctions &found, const std::string &method,
                               const std::string &form) {
    if (!impl_in_scope(*_at.module, *found.impl->module)) {
        error_out_of_scope(*_at.module, value->loc, "'" + describe_type(_types.without_quals(value->sem)) +
                                                     "' becomes a '" + form + "' here through its '" + method + "()'",
                           method, {found.impl->module->name});
    }
}

/**
 * Make `value` the call `value.method()` of `found`'s function, or with `found` null of the bound's or the container's
 * own that checking it finds, its `Member` at `place`, where no name is written, reporting at `value` an impl out of
 * scope, by which it becomes a `form` (spec 3.5, 7.7, 8.8); then check it. True.
 */
bool Checker::make_view(Expr *&value, const TraitFunctions *found, const std::string &method, const std::string &form,
                        const Loc &place) {
    if (found != nullptr) {
        check_view_scope(value, *found, method, form);
    }

    Expr *member = made_member(value, method, place);
    value = made_expr(ExprKind::Call, member->lhs->loc);
    value->lhs = member;

    // Which no inherent or other trait's hides.
    if (const Symbol *function = found != nullptr ? found->find(method) : nullptr) {
        value->called.edit().callee = {.kind = Callee::Kind::Method, .sym = function};
    }

    check_expr(value);

    return true;
}

bool Checker::convert_to_float_param(Expr *a, Expr *b, const Loc &loc) {
    if (is_float_param(a->sem)) {
        convert_value(b, _types.without_quals(a->sem), loc);
    } else if (is_float_param(b->sem)) {
        convert_value(a, _types.without_quals(b->sem), loc);
    }

    return is_float_param(a->sem) || is_float_param(b->sem);
}

/**
 * Report `position`, checked, as the index or bound of a value that has the subscript, as `what` names it, unless it is
 * an integer and no negative constant, which would convert to a `size_t` past the end (spec 7.14).
 */
void Checker::check_slice_position(const Expr *position, const std::string &what) {
    const SemType *type = _types.decayed(position->sem);
    ConstantValue constant = constant_value(position);

    if (!is_unknown(type) && !is_integer(type)) {
        error(position->loc,
              what + " must be an integer, but this one has type '" + describe_type(type) + "' (spec 7.14)");
    } else if (constant.state == ConstantValue::State::Known && constant.value < 0) {
        error(position->loc,
              what + " cannot be negative, but this one is " + decimal_text(constant.value) + " (spec 7.14)");
    }
}

/**
 * End the wait of the slice `?:` `expr`, parentheses aside, for `target`, which is no slice, and convert its branches
 * to it, which ends the wait of each `?:` inside: one with a slice type keeps it, which check_conversion reports, one
 * without gets C23 6.5.16's error; false if `expr` waited for none (spec 7.14).
 */
bool Checker::end_slice_wait(Expr *expr, const SemType *target) {
    if (expr->kind == ExprKind::Paren) {
        return end_slice_wait(expr->lhs, target);
    }

    if (expr->kind != ExprKind::Conditional || !has_slice_branch(expr) ||
        std::erase(_at.waiting_conditionals, expr) == 0) {
        return false;
    }

    bool common = common_slice(expr->lhs->sem, expr->rhs->sem) != nullptr;
    convert_to_item(expr->lhs, target);
    convert_to_item(expr->rhs, target);

    if (!common) {
        branches_type(expr->lhs, expr->rhs, expr->loc, "'?:'");
    }

    return true;
}

/**
 * A new node of `kind` at `loc` in the module's own AST, marked `Expr::made`, such as the `s.at(i)` a slice's `s[i]` is
 * made into (spec 7.14), the `x.as_str()` a value of a string type becomes as a comparison's operand or an argument
 * (view_as_str, spec 7.7, 8.8) and the `x.as_slice()` a container becomes as an argument or in `x[a:b]` (spec 7.14).
 */
Expr *Checker::made_expr(ExprKind kind, const Loc &loc) {
    Expr *made = const_cast<Ast &>(_at.module->ast).make<Expr>(kind, loc);
    made->made = true;

    return made;
}

/**
 * The type of `x[a:b]`, a bound left out or not (spec 7.14), on an array, a slice, a `Str` or a type that gives a slice
 * of its elements (slice_view), with the modules of the impls it calls in scope (sub_slice_imports): on an array of
 * known length with constant bounds, checked here, the node, converted from the array (`converted_from`); else the call
 * `x.slice(a, b)` or `x.slice_from(a)`, on the array converted first, or on the slice that a container's
 * `as_slice_mut()` or `as_slice()` gives, a missing start being 0.
 */
const SemType *Checker::sub_slice_type(Expr *expr) {
    const SemType *object = check_expr(expr->lhs);
    bool array = object->kind == SemKind::Array;
    const SemType *element = array ? object->base : nullptr;

    if (expr->rhs == nullptr) {
        expr->rhs = made_expr(ExprKind::IntLiteral, expr->loc);
        expr->rhs->text = "0";
    }

    for (Expr *position : {expr->rhs, expr->cond}) {
        if (check_expr(position) != nullptr) {
            check_slice_position(position, "a bound");
        }
    }

    if (is_unknown(object) || (array && is_unknown(element)) ||
        reject_type_parameter(object, nullptr, expr->loc, "'[a:b]'")) {
        return _types.unknown();
    }

    std::optional<std::vector<std::string>> homes = sub_slice_imports(object);
    std::string unusable = array ? unusable_type_argument(element, true) : "";

    if (!homes.has_value() || !homes->empty() || !unusable.empty()) {
        error(expr->loc, !homes.has_value() ? "'[a:b]' takes an array, a slice, a 'Str' or a container, such as a "
                                              "'List', with an impl of std::slice's 'AsSlice' or, if it is not const, "
                                              "'AsSliceMut', but this has type '" + describe_type(object) +
                                                  "' (spec 7.14)"
                         : !unusable.empty()  ? "'[a:b]' would make a slice of '" + describe_type(element) +
                                                    "', which cannot be a type argument: " + unusable + " (spec 8.3)"
                                              : "'[a:b]' needs 'import " + homes->front() + ";' (spec 7.14)");
        note_element(expr, expr->loc, true);

        if (homes.has_value() && unusable.empty()) {
            offer_import(*_at.module, homes->front());
        }

        return _types.unknown();
    }

    // A container's part is its slice's.
    if (SliceView given = slice_view(object, true); given.functions != nullptr) {
        make_view(expr->lhs, given.functions, given.method, "", expr->loc);
        object = expr->lhs->sem;
    }

    const SemType *view = array ? _types.tag_type(_types.instance_tag(
                                      *find_module(_program, "std::slice")->scope.find_own("Slice"), {element}))
                                : _types.without_quals(object);

    if (array && object->length.has_value() && converts_to_slice(expr->lhs, element)) {
        std::optional<bool> within = constant_bounds_within(expr, *object->length);

        if (within.has_value()) {
            expr->rare.set(&ExprDetails::converted_from, *within ? object : nullptr);

            return *within ? view : _types.unknown();
        }
    }

    convert_value(expr->lhs, view, expr->lhs->loc);  // an array, or a `?:` with one; a view is one already

    if (array && strip_parens(expr->lhs)->rare->converted_from == nullptr) {
        return _types.unknown();  // refused, with convert_value's error and note
    }

    Expr *member = made_expr(ExprKind::Member, expr->loc);
    member->op = ".";
    member->lhs = expr->lhs;
    member->access.edit().member = Ident{expr->cond != nullptr ? "slice" : "slice_from", expr->loc};
    expr->args = expr->cond != nullptr ? std::vector<Expr *>{expr->rhs, expr->cond} : std::vector<Expr *>{expr->rhs};
    expr->kind = ExprKind::Call;
    expr->lhs = member;
    expr->rhs = nullptr;
    expr->cond = nullptr;

    return compute_type(expr);
}

/**
 * Whether `x[a:b]`'s bounds are within an array of `length`, reported when not; nullopt when one is no constant Cove
 * knows or a negative one, check_slice_position's error (spec 7.14). A missing end is the length.
 */
std::optional<bool> Checker::constant_bounds_within(const Expr *expr, uint64_t length) {
    using State = ConstantValue::State;
    ConstantValue start = constant_value(expr->rhs);
    ConstantValue end = expr->cond != nullptr ? constant_value(expr->cond) : ConstantValue{State::Known, length};

    if (start.state != State::Known || end.state != State::Known || start.value < 0 || end.value < 0) {
        return std::nullopt;
    }

    if (start.value > end.value || end.value > length) {
        error(expr->loc, "'[" + decimal_text(start.value) + ":" + decimal_text(end.value) + "]' is not within the " +
                             decimal_text(length) + " elements of '" + describe_type(expr->lhs->sem) + "' (spec 7.14)");
    }

    return start.value <= end.value && end.value <= length;
}

/**
 * The element type of `a[i]` (or `i[a]`) when one operand is a pointer or array, or of `s[i]` on a type of
 * std_subscripts, which becomes `s.at(i)[0]` or `s.at_mut(i)[0]` (subscript_method) where the impls of the type's own
 * module are in scope (spec 7.14).
 */
const SemType *Checker::index_type(Expr *expr) {
    if (expr->op == ":") {
        return sub_slice_type(expr);
    }

    const SemType *lhs = check_expr(expr->lhs);
    const SemType *rhs = check_expr(expr->rhs);

    if (reject_type_parameter(lhs, rhs, expr->loc, "'[]'")) {
        return _types.unknown();
    }

    // `s[i]` is `*s.at(i)`, or `*s.at_mut(i)` on a container that is not const, made `s.at(i)[0]` so that the node
    // stays a subscript (spec 7.14).
    if (std_subscripts(lhs) != nullptr) {
        const Module &home = *lhs->tag->sym->module;

        if (!impl_in_scope(*_at.module, home)) {
            error(expr->loc, "'[]' on '" + describe_type(lhs) + "' needs 'import " + home.name + ";' (spec 7.14)");
            offer_import(*_at.module, home.name);

            return _types.unknown();
        }

        check_slice_position(expr->rhs, "an index");

        Expr *member = made_expr(ExprKind::Member, expr->loc);
        member->op = ".";
        member->lhs = expr->lhs;
        member->access.edit().member = Ident{subscript_method(lhs, "at"), expr->loc};
        expr->lhs = made_expr(ExprKind::Call, expr->loc);
        expr->lhs->lhs = member;
        expr->lhs->args = {expr->rhs};
        expr->rhs = made_expr(ExprKind::IntLiteral, expr->loc);
        expr->rhs->text = "0";

        return index_type(expr);
    }

    const SemType *element = operands_type(OperatorForm::Binary, "[]", expr->lhs, expr->rhs, expr->loc);

    // A vector's lane or a matrix's column; a constant past the last would read a 3-lane vector's hidden fourth lane,
    // or past the matrix (spec 7.11, 7.17).
    if (element != nullptr && (lhs->kind == SemKind::Vector || lhs->kind == SemKind::Matrix)) {
        bool matrix = lhs->kind == SemKind::Matrix;
        std::string part = matrix ? "column" : "lane";
        ConstantValue index = constant_value(expr->rhs);

        if (index.state == ConstantValue::State::Known && index.value >= lhs->lanes) {
            error(expr->rhs->loc, part + " " + std::to_string(static_cast<unsigned long long>(index.value)) +
                                      " is past the last " + part + " of '" + describe_type(lhs) + "', which has " +
                                      std::to_string(lhs->lanes) + (matrix ? " (spec 7.17)" : " (spec 7.11)"));
        }

        return _types.with_quals(lhs->base, lhs->quals);  // qualified as the vector or matrix it is part of
    }

    return element != nullptr ? element : _types.unknown();
}

/**
 * The type `.m` or `->m` looks into: the pointee for `->`, or for `.` what is left after stripping all pointer levels
 * (counted in `expr->auto_derefs`). Null if `->` has a non-pointer operand, which find_member reports.
 */
const SemType *Checker::member_target(Expr *expr, const SemType *object) {
    if (expr->op != ".") {
        const SemType *pointer = _types.decayed(object);

        return is_pointer(pointer) ? pointer->base : nullptr;
    }

    const SemType *target = object;

    for (expr->auto_derefs = 0; target->kind == SemKind::Pointer; target = target->base) {
        expr->auto_derefs++;
    }

    return target;
}

/** Report the `->` of `member`, whose operand, of type `object`, is no pointer to a structure or union. */
void Checker::reject_arrow(const Expr *member, const SemType *object) {
    const auto &[name, loc] = member->access->member;

    if (as_c_reads() == nullptr) {
        error(loc, "'->" + name + "' needs a pointer to a struct or union, but the operand has type '" +
                       describe_type(object) + "' (C23 6.5.3.4)");
        note_element(member->lhs, loc, element_member(member, false));
    }
}

/**
 * Check the operand of `.m` or `->m` and look `m` up in the record it reaches, recording auto-deref for `.` (spec 4.1)
 * and reporting a missing or ambiguous member. Incomplete when there is nothing to look into. A method `called`
 * through `.` is first looked for in the impls of each pointer level, outermost first, and a built-in type's (spec 3.8);
 * a function-like macro replaces the name only where it `expands`, no `)` between it and the call's `(` (spec 2.4).
 * What it reports of the member stays at the member's text, from its operator to its name: check_expr postpones that
 * text's diagnostics in an expansion call until printing tells whether C calls the member (spec 2.4).
 */
MemberLookup Checker::find_member(Expr *member, bool called, bool expands) {
    const SemType *object = check_unread(member->lhs);
    const auto &[name, loc] = member->access->member;
    NameUse use = called ? NameUse::Callee : NameUse::Read;
    int depth = 0;

    // A member name not yet typed, which the parser reported: nothing to look up.
    if (name.empty()) {
        return MemberLookup{.outcome = MemberLookup::Outcome::Incomplete};
    }

    for (const SemType *level = object; called && member->op == "." && level->kind == SemKind::Pointer;
         level = level->base, depth++) {
        MemberLookup found = lookup_impl_member(level, name);

        if (found.outcome != MemberLookup::Outcome::NotFound) {
            member->auto_derefs = depth;
            report_member_lookup(member->access->member, level, found, member, use);

            return found;
        }
    }

    const SemType *target = member_target(member, object);
    MemberLookup incomplete{.outcome = MemberLookup::Outcome::Incomplete};

    if (target == nullptr && (!is_unknown(object) || is_half(object))) {
        reject_arrow(member, object);

        return incomplete;
    }

    // A swizzle counts as a field, before impl methods (spec 7.11).
    if (target != nullptr && target->kind == SemKind::Vector && reads_field(target, name)) {
        return swizzle_member(member, target);
    }

    if (!note_null_tests(member, object)) {
        return incomplete;
    }

    if (!is_unknown(target) && target->kind == SemKind::Param && !target->param->bounds.empty()) {
        return bound_member(member->access->member, target);
    }

    // With nothing to look into, the member prints as written, which a macro of the file reaches, a warning
    // (check_written_member); else whether `.` prints as `.` or `->` depends on the type Cove cannot tell (spec 4.1),
    // and `?.` takes it for one pointer level.
    if (is_unknown(target)) {
        const SemType *blind = is_unknown(object) ? object : target;
        bool reported = check_written_member(member->access->member, nullptr, expands, blind);

        if (!reported && member->op == ".") {
            note_unknown(blind, member->null_safe ? "'?." + name + "' takes it for a pointer"
                                                  : "'." + name + "' is printed as written", loc);
        }

        // The member's type is one Cove cannot tell for the same reason, not the type itself, which a later use does not
        // warn about again where this one warned.
        const SemType *untold = blind != nullptr && !blind->reason.empty() ? _types.untold(blind->reason) : nullptr;
        incomplete.untold = untold != nullptr && (reported || member->op == ".") ? _types.reported(untold) : untold;

        return incomplete;
    }

    if (reject_type_parameter(target, nullptr, loc, "'" + std::string(member->op) + name + "'")) {
        return incomplete;
    }

    // A built-in, vector or matrix type's method, else a static function, which the caller reports (spec 3.8).
    bool builtin = target->kind == SemKind::Builtin || target->kind == SemKind::Vector ||
                   target->kind == SemKind::Matrix;

    if (builtin && !functions_of(_impls, target).impls.empty()) {
        MemberLookup found = lookup_impl_member(target, name);
        Symbol *function = found.outcome == MemberLookup::Outcome::NotFound
                               ? lookup_type_impls(target, name, ImplFunctionKind::Static).any()
                               : nullptr;
        found = function != nullptr
                    ? MemberLookup{.outcome = MemberLookup::Outcome::Method, .function = function, .owner = target}
                    : found;

        // One no impl in scope defines is reported below, as for a type without impls.
        if (found.outcome != MemberLookup::Outcome::NotFound) {
            report_member_lookup(member->access->member, target, found, member, use);

            return found;
        }
    }

    if (!is_record(target)) {
        std::vector<std::string> modules = method_modules(member->access->member, target, member, use);

        if (!modules.empty()) {
            error_out_of_scope(*_at.module, loc, "'" + describe_type(object) + "' has no method named '" + name + "'",
                               name, modules);
        } else if (member->op == "->") {
            reject_arrow(member, object);
        } else if (member->op == "." && called) {
            // The trait that gives an `int` a method of the name may tell why this type has none.
            const Symbol *of_int = lookup_impl_member(_types.builtin(BuiltinKind::Int), name).function;
            error(loc, "'" + describe_type(object) + "' has no method named '" + name + "'" +
                           why_lacking(_impls, target, of_int != nullptr ? of_int->impl->trait : nullptr) +
                           " (spec 3.8)");
            suggest_member(member->access->member, target, use);
        } else if (member->op == "." && target->kind == SemKind::Vector) {
            error(loc, "'." + name + "' is neither a swizzle, written with 'x', 'y', 'z' and 'w', nor a "
                       "method of '" + describe_type(target) + "' (spec 7.11)");
        } else if (member->op == ".") {
            error(loc, "'." + name + "' needs a struct or union, but the operand has type '" +
                       describe_type(object) + "' (spec 4.1)");
        }

        return incomplete;
    }

    TagInfo &tag = *target->tag;
    MemberLookup found = lookup_member(tag, member->access->member, called);

    if (found.outcome == MemberLookup::Outcome::Incomplete && report_incomplete(target, loc)) {
        return found;
    }

    report_member_lookup(member->access->member, target, found, member, use);

    // A field prints as written, as does its composed path.
    bool field = found.outcome == MemberLookup::Outcome::Field;

    for (const Field *composed : field ? found.path : std::vector<const Field *>{}) {
        check_written_member(Ident{composed->name, loc}, &tag, false);
    }

    if (found.prints_as_written()) {
        check_written_member(member->access->member, &tag, expands);
    }

    member->access.edit().composed_path = dotted_path(found.path);
    member->access.edit().field = found.field;
    report_arrow_promotion(*member, found);

    return found;
}

/**
 * Check the swizzle `member` of `vector` (spec 7.11): one letter is a lane of the lane type, several a new vector of
 * that many lanes, whose object is held in a temporary unless it names a variable that is not volatile, so it is read
 * once. Incomplete after an error.
 */
MemberLookup Checker::swizzle_member(Expr *member, const SemType *vector) {
    const auto &[letters, loc] = member->access->member;
    std::string type = describe_type(vector);
    std::string lanes = std::to_string(vector->lanes);
    size_t past = letters.find_first_not_of(SWIZZLE_LETTERS.substr(0, vector->lanes));
    std::string written(member->null_safe ? "?." : member->op);

    if (written != ".") {
        error(loc, "a swizzle follows '.', which reaches through pointers, not '" + written + "' (spec 4.1, 7.11)");
    } else if (vector->lanes > MAX_SWIZZLE_LETTERS) {
        error(loc, "swizzles read vectors of up to 4 lanes, and '" + type + "' has " + lanes + "; use a subscript such "
                   "as 'v[0]' (spec 7.11)");
    } else if (past != std::string::npos) {
        error(loc, "'" + type + "' has " + lanes + " lanes, so it has no lane '" + letters[past] + "' (spec 7.11)");
    }

    if (written != "." || vector->lanes > MAX_SWIZZLE_LETTERS || past != std::string::npos) {
        return MemberLookup{.outcome = MemberLookup::Outcome::Incomplete};
    }

    member->swizzle = true;

    if (letters.size() > 1 && (!names_variable(member->lhs) || (vector->quals & QUAL_VOLATILE) != 0)) {
        hold_temporary(member, VALUE_TEMPORARY, _types.without_quals(vector));
    }

    const SemType *lane = vector->base;
    const SemType *field = letters.size() == 1 ? lane : _types.vector(lane, static_cast<uint8_t>(letters.size()));
    return MemberLookup{.outcome = MemberLookup::Outcome::Field, .field = _types.keep_field(Field{letters, field})};
}

/**
 * Check a write into a swizzle of several lanes, `v.zx = w` or `v.xy += w` (spec 7.11): each lane named once. The value
 * goes in a temporary, and the object's address in another unless it names a variable, in place of the read's own.
 */
void Checker::swizzle_write(Expr *assign) {
    Expr *member = strip_parens(assign->lhs);
    const auto &[letters, loc] = member->access->member;

    for (size_t i = 0; i < letters.size(); i++) {
        if (letters.find(letters[i], i + 1) != std::string::npos) {
            error(loc, "a swizzle that is written names each lane once, but '." + letters + "' names '" +
                       letters[i] + "' twice (spec 7.11)");

            return;
        }
    }

    if (_at.statement != nullptr) {
        std::erase(_at.statement->temporaries.edit(), member);
    }

    member->rare.set(&ExprDetails::temporary_types, {});
    hold_temporary(assign, VALUE_TEMPORARY, member->sem);

    if (!names_variable(member->lhs)) {
        const SemType *object = member->lhs->sem;

        for (int level = 0; level < member->auto_derefs; level++) {
            object = object->base;
        }

        hold_temporary(assign, ADDRESS_TEMPORARY, _types.pointer_to(object));
    }
}

/** Report `p->x` where `x` is promoted: `->` keeps its C meaning, so only `.` and the full path reach it (spec 5.2). */
void Checker::report_arrow_promotion(const Expr &member, const MemberLookup &found) {
    if (member.op != "->" || found.outcome != MemberLookup::Outcome::Field || found.path.empty()) {
        return;
    }

    const auto &[name, loc] = member.access->member;
    std::string path = dotted_path(found.path);

    error(loc, "'" + name + "' is promoted through '" + path + "'; use '.' or write the full path '" +
                   path + "." + name + "', since '->' keeps its C meaning (spec 4.2, 5.2)");
}

namespace {

/** `'a'`, `'a' and 'b'` or `'a', 'b' and 'c'`: each name quoted. */
std::string quoted_list(const std::vector<std::string> &names) {
    std::string text;

    for (size_t i = 0; i < names.size(); i++) {
        std::string separator = i == 0 ? "" : (i + 1 == names.size() ? " and " : ", ");
        text += separator + "'" + names[i] + "'";
    }

    return text;
}

} // namespace

std::string incomplete_c_tag_message(const TagInfo &tag) {
    if (!tag.c_declared_only) {
        return "'" + tag.name() + "' is incomplete here: neither a header of this module's C file nor a Cove type its C " +
               "reads declares it, so C reads it as a new, incomplete type (spec 2.4)";
    }

    std::vector<std::string> files;

    for (const CPlace &place : tag.c_definitions) {
        files.push_back(place.file.substr(place.file.rfind('/') + 1));
    }

    std::string defining = files.empty() ? "no header of the program defines it"
                                         : quoted_list(files) + (files.size() == 1 ? " defines it" : " define it");

    return "'" + tag.name() + "' is incomplete here: this module's C file declares it but does not define it; " +
           defining + " (spec 2.4)";
}

namespace {

/**
 * The C struct or union with no definition that `type` holds by value (spec 2.4): itself when `whole`, else an array's
 * element or a results list's member, at any depth; null if none.
 */
const TagInfo *incomplete_held(const SemType *type, bool whole) {
    bool holds = type->kind == SemKind::Array || type->kind == SemKind::Results;

    if (type->kind == SemKind::Tag) {
        return whole && undefined_c_tag(*type->tag) ? type->tag : nullptr;
    }

    for (const SemType *part : type_parts(type)) {
        if (const TagInfo *held = incomplete_held(part, holds)) {
            return held;
        }
    }

    return nullptr;
}

/** The warning for a use of `tag` that needs it complete when its name has the form of a generated C name. */
std::string untold_tag_message(const TagInfo &tag) {
    return "Cove cannot tell whether '" + tag.name() + "' is complete here: its name has the form of a C name the " +
           "generated C makes for an instance, a copy or a results struct (spec 3.6, 8.5), which Cove does not look " +
           "up, so the C compiler checks it";
}

} // namespace

/**
 * Report a use at `loc` that needs `type` complete when it holds by value a C struct or union with no definition the
 * module's C reads (spec 2.4): an error, naming the tag of another kind the module's C declares under its name where
 * there is one (other_kind_tag), or a warning that Cove cannot tell for a generated C name (generated_c_name).
 *
 * @param whole - `type` itself must be complete, not only an array's elements, as for a declaration that is no
 * definition.
 * @returns true if it reports an error.
 */
bool Checker::report_incomplete(const SemType *type, const Loc &loc, bool whole) {
    const TagInfo *held = type != nullptr ? incomplete_held(_types.without_quals(type), whole) : nullptr;

    if (held == nullptr) {
        return false;
    }

    std::string other = held->c_declared_only ? "" : other_kind_tag(*held);

    if (generated_c_name(_program, without_keyword(held->name()))) {
        warning(loc, untold_tag_message(*held));

        return false;
    }

    if (!other.empty()) {
        error(loc, "'" + held->name() + "' does not name a tag C can read here: this module's C declares '" + other +
                       "', and C rejects a tag written with another keyword (spec 2.4)");
    } else {
        error(loc, incomplete_c_tag_message(*held));
    }

    return true;
}

/**
 * The tag of `tag`'s name and another kind that the module's C reads, from its C file or a Cove type (printed_c_tag),
 * spelled with its keyword: `struct shape` for `union shape`; else empty.
 */
std::string Checker::other_kind_tag(const TagInfo &tag) {
    std::string name = without_keyword(tag.name());

    for (TagKind kind : {TagKind::Struct, TagKind::Union, TagKind::Enum}) {
        bool other = kind != tag.kind && _at.module != nullptr;

        if (other && (c_tag_in(*_at.module, kind, name) != nullptr ||
                      printed_c_tag(*_at.module, kind, name) != nullptr)) {
            return c_tag_key(kind, name);
        }
    }

    return "";
}

/**
 * Report a pointer step at `loc` over a value of `type`, after decay, when C needs its pointee complete, no undefined
 * struct or union (spec 2.4) and no array of unknown length; true if it reports an error, after which the step's result
 * is unknown, so no use of it reports it again.
 */
bool Checker::report_pointer_step(const SemType *type, const Loc &loc) {
    const SemType *pointer = _types.decayed(type);
    const SemType *pointee = is_pointer(pointer) ? _types.without_quals(pointer->base) : nullptr;

    bool unsized = pointee != nullptr && pointee->kind == SemKind::Array && !pointee->length && !pointee->untold_length;

    if (pointee == nullptr || (!unsized && incomplete_held(pointee, true) == nullptr) ||
        as_c_reads() != nullptr) {
        return false;
    }

    if (unsized) {
        error(loc, "a step over '" + describe_type(pointee) + "' needs its length (C23 6.5.7)");
    }

    return unsized || report_incomplete(pointee, loc);
}

namespace {

/**
 * The argument to suggest for `Tr::m(p)` when `access` reached `m` through composed fields: the composed field's
 * address, `&c.base` or `&p->base`, for a receiver that is a plain name; else empty.
 */
std::string promoted_self_argument(const Expr *access, const MemberLookup &found) {
    if (access == nullptr || access->lhs->kind != ExprKind::Name) {
        return "";
    }

    std::string object = access->lhs->name.spelling();
    std::string path = dotted_path(found.path);
    int derefs = access->op == "->" ? 1 : access->auto_derefs;

    if (derefs == 0) {
        return "&" + object + "." + path;
    }

    std::string stars(static_cast<size_t>(derefs - 1), '*');

    return "&" + (derefs == 1 ? object : "(" + stars + object + ")") + "->" + path;
}

/**
 * Report `m` defined by several trait impls in scope (spec 3.4 step 4). For a promoted method the traits belong to the
 * composed struct, which `Tr::m` must be given a pointer to, since trait impls do not transfer (spec 5.3).
 */
void report_ambiguous_traits(const Ident &member, const std::string &record, const MemberLookup &found,
                             const Expr *access) {
    const std::string &name = member.name;
    bool promoted = !found.path.empty();
    std::string owner = promoted ? impl_type_spelling(*found.candidates.front()->impl->type) : record;
    std::string argument = promoted ? promoted_self_argument(access, found) : "p";
    std::string pointing = argument.empty() ? " with 'p' pointing at the composed '" + owner + "'" : "";
    argument = argument.empty() ? "p" : argument;
    std::string traits;
    std::string calls;

    for (const Symbol *candidate : found.candidates) {
        const std::string &trait = candidate->impl->trait->name;
        traits += (traits.empty() ? "" : ", ") + trait;
        calls += (calls.empty() ? "" : " or ") + ("'" + trait + "::" + name + "(" + argument + ")'");
    }

    error(member.loc, "'" + name + "' is defined by more than one trait implemented by '" + owner + "' (" + traits +
                          "); call it as " + calls + pointing + " (spec 3.4)");
}

/** Report `m` provided by several structs at one composition depth (spec 5.2). */
void report_clash(const Ident &member, const std::string &record, const MemberLookup &found) {
    error(member.loc, "'" + member.name + "' is ambiguous in '" + record + "': " + quoted_list(found.clashes) +
                          " are at the same depth; write the full path (spec 5.2)");
}

} // namespace

/**
 * Report a member lookup that found no member, several trait functions (spec 3.4 step 4) or a clash (spec 5.2).
 *
 * @param member the member name as written
 * @param target the record looked into
 * @param found the lookup's outcome
 * @param access the `.m` or `->m` expression, or null for a designator
 * @param use what the member is used as: Callee, Read or, for a designator, Field
 */
void Checker::report_member_lookup(const Ident &member, const SemType *target, const MemberLookup &found,
                                   const Expr *access, NameUse use) {
    std::string record = describe_type(target);

    if (found.outcome == MemberLookup::Outcome::NotFound) {
        std::vector<std::string> modules = method_modules(member, target, access, use);
        error_out_of_scope(*_at.module, member.loc,
                           "'" + record + "' has no member named '" + member.name + "'" +
                               operator_only(functions_of(_impls, target), nullptr, member.name),
                           member.name, modules);

        if (access != nullptr) {
            note_element(access->lhs, member.loc, element_member(access, use == NameUse::Callee));
        }

        if (modules.empty()) {
            suggest_member(member, target, use);
            offer_function(_program, *_at.module, member, target);
        }
    } else if (found.outcome == MemberLookup::Outcome::Ambiguous) {
        report_ambiguous_traits(member, record, found, access);
    } else if (found.outcome == MemberLookup::Outcome::Clash) {
        report_clash(member, record, found);
    }
}

/**
 * The modules to import for `member`, by the types whose impls its lookup in `target` searched (spec 3.8, 5.2, 5.3);
 * none for a designator, nor for an `->` on a pointer to a pointer or that C reads otherwise (reject_arrow).
 */
std::vector<std::string> Checker::method_modules(const Ident &member, const SemType *target, const Expr *access,
                                                 NameUse use) {
    bool arrow = access != nullptr && access->op == "->" && !is_record(target);

    if (use == NameUse::Field || (arrow && (is_pointer(target) || as_c_reads() != nullptr))) {
        return {};
    }

    std::vector<SearchedOwner> owners;
    std::vector<ComposedStruct> depth{ComposedStruct{.path = {}, .tag = target->tag}};
    const SemType *object = use == NameUse::Callee && access->op == "." ? access->lhs->sem : target;

    for (; object->kind == SemKind::Pointer; object = object->base) {
        owners.emplace_back(object, ImplFunctionKind::Method);
    }

    owners.emplace_back(target, ImplFunctionKind::Method);

    while (is_record(target) && !(depth = next_depth(depth, *target->tag)).empty()) {
        for (const ComposedStruct &composed : depth) {
            owners.emplace_back(_types.tag_type(*composed.tag), ImplFunctionKind::Method);
        }
    }

    owners.emplace_back(target, ImplFunctionKind::Static);

    return missing_impl_modules(_program, *_at.module, owners, member.name);
}

/** Suggest for `member`, which `target` lacks, a field or, unless `use` is Field, a method; in a call, a callable one. */
void Checker::suggest_member(const Ident &member, const SemType *target, NameUse use) {
    const std::vector<Field> fields = is_record(target) ? target->tag->fields : std::vector<Field>{};
    std::vector<std::string> own;  // a C struct's fields are in no module's text
    std::ranges::transform(fields, std::back_inserter(own), &Field::name);

    suggest_spelling(*_at.module, member, own, [&](const std::string &meant) {
        MemberLookup found = is_record(target)
                                 ? lookup_member(*target->tag, Ident{meant, member.loc}, use == NameUse::Callee)
                                 : lookup_impl_member(target, meant);

        return (found.field != nullptr && (use != NameUse::Callee || is_callable(found.field->type))) ||
               (use != NameUse::Field && found.outcome == MemberLookup::Outcome::Method &&
                found.function->decl->has_self);
    });
}

/**
 * The type of `field`, which `member` reads: with the qualifiers of the object it is part of (C23 6.5.3.4), `atomic`
 * aside, as C defines no such read; a swizzle of several lanes is a new vector, no part of its object (spec 7.11).
 */
const SemType *Checker::field_type(const Expr *member, const Field &field) {
    bool part = !member->swizzle || field.type->kind != SemKind::Vector;

    return _types.with_quals(view(field.type), part ? member_object(member)->quals & ~QUAL_ATOMIC : 0);
}

/** The type of `.m` or `->m` used as a value: a field's type (spec 4.1); a method must be called (spec 3.4). */
const SemType *Checker::member_type(Expr *expr) {
    MemberLookup found = find_member(expr, false, false);
    const auto &[name, loc] = expr->access->member;

    if (found.outcome == MemberLookup::Outcome::Field) {
        return field_type(expr, *found.field);
    }

    if (found.outcome == MemberLookup::Outcome::Method) {
        const Symbol &function = *found.function;
        std::optional<bool> fits = element_member(expr, false);  // calling it would be wrong where the element has one
        error(loc, "'" + function.name + "' is a method of '" + impl_type_spelling(*function.impl->type) + "'" +
                       (fits ? "" : "; call it, as in 'x." + function.name + "()'") + " (spec 3.4)");
        note_element(expr->lhs, loc, fits);
    }

    if (found.outcome == MemberLookup::Outcome::Bound) {
        error(loc, "'" + name + "' is a method of trait '" + found.bound->to.sym()->name +
                       "'; call it, as in 'x." + name + "()' (spec 3.4)");
    }

    return found.untold != nullptr ? found.untold : _types.unknown();
}

/** The type of a cast or compound literal: the written type. */
const SemType *Checker::cast_type(Expr *expr) {
    check_type_exprs(expr->type);

    const SemType *operand = check_expr(expr->lhs);
    const SemType *type = lower_type(expr->type);

    // `(T)MACRO` where the macro gives the braces is C's compound literal, printed as written (spec 2.4).
    const MacroAnswer *braces = expr->kind == ExprKind::Cast ? initializer_answer(expr->lhs, type) : nullptr;

    if (braces != nullptr && braces->value != nullptr) {
        expr->kind = ExprKind::CompoundLiteral;
        expr->init = const_cast<Ast &>(_at.module->ast).make<Initializer>(expr->lhs->loc);
        expr->init->expr = std::exchange(expr->lhs, nullptr);
    }

    bool to_void = expr->kind == ExprKind::Cast && is_void(type);

    if (expr->kind == ExprKind::Cast && !reject_vector_cast(expr, operand, type)) {
        return _types.unknown();
    }

    if (expr->kind == ExprKind::Cast && !to_void && reject_type_parameter(operand, type, expr->loc, "a cast")) {
        return _types.unknown();
    }

    if (expr->kind == ExprKind::Cast) {
        check_record_cast(expr, operand, type);
    } else {
        report_incomplete(type, expr->loc);
    }

    check_initializer(expr->init, type);

    return completed_array(type, expr->init);
}

/**
 * Report `cast`, of `operand` to `type`, when it keeps the bytes of a vector where a side is a `T` or a vector of `T`
 * lanes, whose bytes the copy's argument decides: only a vector of the same lane with as many stored lanes has as many
 * in every copy (spec 7.11, 8.4). False after an error.
 */
bool Checker::reject_vector_cast(const Expr *cast, const SemType *operand, const SemType *type) {
    const SemType *to = _types.without_quals(type);
    const SemType *from = _types.without_quals(_types.decayed(operand));
    auto by_param = [](const SemType *t) {
        return is_float_param(t) || (t->kind == SemKind::Vector && t->base->kind == SemKind::Param);
    };
    bool vector = to->kind == SemKind::Vector || from->kind == SemKind::Vector;
    bool same_bytes = to->kind == SemKind::Vector && from->kind == SemKind::Vector && to->base == from->base &&
                      stored_lanes(to->lanes) == stored_lanes(from->lanes);

    if (!vector || !(by_param(to) || by_param(from)) || is_unknown(to) || is_unknown(from) || same_bytes) {
        return true;
    }

    error(cast->loc, "cannot cast '" + describe_type(from) + "' to '" + describe_type(to) + "': a cast between a " +
                         "vector and another type keeps its bytes, and a 'T' or 'T<N>' has as many as the copy's " +
                         "'float' or 'double' gives (spec 7.11, 8.4)");

    return false;
}

/**
 * Report `cast`, at its `(`, when C23 6.5.5 rejects it for a structure or union as its `type` or `operand`'s type,
 * `void` and clang's GNU cast to a union from a member's type aside; where Cove cannot tell, the operand's or the
 * type's reason, and nothing for an operand an earlier error left untold.
 */
void Checker::check_record_cast(const Expr *cast, const SemType *operand, const SemType *type) {
    const SemType *to = _types.without_quals(type);
    const SemType *from = _types.without_quals(_types.decayed(operand));
    // C makes a matrix a structure (spec 7.17).
    bool to_struct = is_record(to) || to->kind == SemKind::Matrix;

    if (is_void(to)) {
        return;
    }

    if (!to_struct && !is_record(from) && from->kind != SemKind::Matrix) {
        check_scalar_cast(cast, operand, type);

        return;
    }

    bool to_union = is_record(to) && to->tag->kind == TagKind::Union;
    Compatibility takes = to_union ? union_member(to, from) : to_struct ? Compatibility::No : compatible(to, from);
    bool told = !is_unknown(from) || !from->spelling.empty();  // describe_type spells it
    std::string value = told ? "'" + describe_type(from) + "'" : "a value Cove cannot tell the type of";

    if (takes == Compatibility::Unknown && is_unknown(to) && !to->reason.empty() && !to->reported) {
        warning(cast->loc, "Cove cannot tell the type cast to, so only the C compiler checks this cast of '" +
                               describe_type(from) + "': " + to->reason + " (spec 2.4)");
    } else if (takes == Compatibility::Unknown && to_union && !is_unknown(from)) {
        warning(cast->loc, "Cove cannot tell whether '" + describe_type(to) + "' has a member of the type " + value +
                               ", as it does not compute an array length or a member's type there, so only the C compiler "
                               "checks this cast (spec 2.4)");
    } else if (takes == Compatibility::Unknown) {
        note_unknown(operand, "only the C compiler checks its cast to '" + describe_type(type) + "'", cast->loc);
    }

    if (takes == Compatibility::No && !(is_unknown(from) && from->reason.empty()) && as_c_reads() == nullptr) {
        error(cast->loc, "cannot cast " + value + " to '" + describe_type(type) +
                             "': a cast converts a scalar to a scalar type, anything to 'void', or, as a GNU "
                             "extension clang accepts, a value of one of a union's member types to the union (C23 "
                             "6.5.5)");
        note_element(cast->lhs, cast->loc, !to_struct && element_converts(pointed_element(cast->lhs), to));
    }
}

/** Whether `from` has the type of an own member of the union `to`, as clang's GNU cast requires; Unknown if untold. */
Compatibility Checker::union_member(const SemType *to, const SemType *from) {
    const std::vector<Field> *fields = fields_of(*to->tag);

    if (fields == nullptr) {
        return Compatibility::Unknown;
    }

    Compatibility found = Compatibility::No;

    // A member flattened from an anonymous one is none of the union's own members, which clang's cast compares.
    for (const Field &field : *fields) {
        if (field.anonymous == nullptr) {
            // `_Atomic` stays: clang compares the member's type with the operand's value, never atomic (C23 6.3.2.1).
            const SemType *member = _types.with_quals(_types.without_quals(field.type), field.type->quals & QUAL_ATOMIC);
            found = std::max(found, same_c_type(member, from));
        }
    }

    return found;
}

/**
 * How the pointer `from` converts to the pointer `to` (C23 6.5.17.2), qualifiers but `atomic` aside behind the pointers
 * and arrays both have: one lost at the first level is check_conversion's to report, one below it the C compiler's.
 */
Compatibility Checker::pointers_convert(const SemType *to, const SemType *from) {
    if (is_void(to->base) || is_void(from->base)) {
        return Compatibility::Yes;
    }

    while (to->kind == from->kind && (is_pointer(to) || to->kind == SemKind::Array)) {
        if ((to->length && from->length && to->length != from->length) ||
            ((to->base->quals ^ from->base->quals) & QUAL_ATOMIC) != 0) {
            return Compatibility::No;
        }

        to = _types.without_quals(to->base);
        from = _types.without_quals(from->base);
    }

    // Two vectors convert by their lanes' values, at any level (spec 7.11).
    bool vectors = to->kind == SemKind::Vector && from->kind == SemKind::Vector && to->lanes == from->lanes;

    return vectors && same_lanes(to->base, from->base) ? Compatibility::Yes : compatible(to, from);
}

/**
 * How `value` converts to `target` as if by assignment by the rules Cove judges, reporting nothing: No where it breaks
 * spec 7.17's or 7.11's shape rule (shape_rule), by `compatible` where either is a structure or union, by
 * pointers_convert for two pointers, else Yes, the rest being the C compiler's, unless Cove cannot tell `value`. With
 * `members`, for an argument at a header's transparent union `target`, also by the best of its own members' types (spec
 * 7.1). Sets `undecided` where a type parameter behind a pointer decides, which each copy judges again (spec 8.4).
 */
Compatibility Checker::judge_conversion(const SemType *target, const SemType *value, bool members, bool &undecided) {
    const SemType *to = _types.without_quals(target);
    const SemType *from = _types.without_quals(_types.decayed(value));
    ShapeRule rule = shape_rule(target, value);
    bool untold = is_unknown(from) && from->spelling.empty();  // a spelled C type, as _Float16, is the C compiler's
    undecided = undecided || rule == ShapeRule::Undecided;
    Compatibility found = rule == ShapeRule::Undecided                             ? Compatibility::Yes
                          : rule != ShapeRule::None                                ? Compatibility::No
                          : is_record(to) || is_record(from)                       ? compatible(to, from)
                          : is_pointer(to) && is_pointer(from)                     ? pointers_convert(to, from)
                          : untold                                                 ? Compatibility::Unknown
                                                                                   : Compatibility::Yes;

    if (rule == ShapeRule::None && found != Compatibility::Yes && is_pointer(to) && is_pointer(from) &&
        (holds_param(to) || holds_param(from))) {
        undecided = true;
        found = Compatibility::Yes;
    }

    if (!members) {
        return found;
    }

    const std::vector<Field> *fields = fields_of(*to->tag);

    if (fields == nullptr) {
        return std::max(found, Compatibility::Unknown);
    }

    // A member flattened from an anonymous one is none of the union's own members, which clang compares.
    for (const Field &field : *fields) {
        if (field.anonymous == nullptr) {
            found = std::max(found, judge_conversion(field.type, value, false, undecided));
        }
    }

    return found;
}

} // namespace cove
