// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// [[exact]] parameters (spec 7.13): the argument of one takes no implicit conversion. It must have the parameter's type,
// or be a constant the parameter's type holds exactly; parentheses are looked through, and each branch of `?:` is
// judged on its own, after the `?:` converts it to its type without changing its value.

#include <cctype>
#include <cmath>
#include <cstdlib>
#include <string>

#include "sema/check_internal.h"
#include "support/diag.h"

namespace cove {

namespace {

/** The digits of the floating literal `text`, without digit separators and suffix; `suffix` becomes `f`, `l` or `d`. */
std::string floating_digits(std::string_view text, char &suffix) {
    std::string digits(text);
    std::erase(digits, '\'');  // C23's digit separators
    suffix = static_cast<char>(std::tolower(static_cast<unsigned char>(digits.back())));
    bool hex = digits.size() > 1 && (digits[1] == 'x' || digits[1] == 'X');

    // A hexadecimal literal's `f` is a digit; its suffix comes after the exponent `p`.
    if (suffix == 'l' || (suffix == 'f' && (!hex || digits.find_first_of("pP") < digits.size() - 1))) {
        digits.pop_back();
    } else {
        suffix = 'd';
    }

    return digits;
}

/**
 * True if the real floating type `to` holds the value of the floating literal `text` exactly, negated or not (spec
 * 7.13): a `float` literal fits every real floating type, a `double` one `double` and `long double`, and `float` when
 * its value survives the round trip. A `long double` literal reaches here only for a `long double` `to`.
 */
bool fits_floating(std::string_view text, const SemType *to) {
    char suffix = 'd';
    std::string digits = floating_digits(text, suffix);

    if (suffix != 'd' || to->builtin == BuiltinKind::LongDouble) {
        return true;
    }

    // strtod reads the C locale, whose decimal point is `.`, as Cove never calls setlocale.
    double real = std::strtod(digits.c_str(), nullptr);

    return to->builtin == BuiltinKind::Double || static_cast<double>(static_cast<float>(real)) == real;
}

/** Report that Cove cannot tell whether the value `names` names, at `leaf`, converts, as it does not know `what`. */
void report_cannot_tell(const Expr *leaf, const ExactNames &names, const std::string &what) {
    error(leaf->loc, "cannot tell whether " + names.value + " converts to " + names.parameter + ", since Cove does not "
                     "know " + what + "; cast the " + names.noun + " to the type it should have" + names.fix + " (spec 7.13)");
}

/** Report that the value `names` names, the constant `shown` at `leaf`, is one `to` does not hold exactly (7.13). */
void report_unheld_constant(const Expr *leaf, const SemType *to, const ExactNames &names, const std::string &shown) {
    error(leaf->loc, names.value + " is the constant " + shown + ", which " + names.parameter + " of type '" +
                         describe_type(to) + "' does not hold exactly on every 64-bit target" + names.fix + " (spec 7.13)");
}

/** True for a pointer to an object type. */
bool is_object_pointer(const SemType *type) {
    return type->kind == SemKind::Pointer && type->base->kind != SemKind::Function;
}

} // namespace

bool float_keeps_literal(std::string_view text) {
    char suffix = 'd';
    std::string digits = floating_digits(text, suffix);
    float narrow = std::strtof(digits.c_str(), nullptr);

    return !std::isinf(narrow) && (narrow != 0 || std::strtod(digits.c_str(), nullptr) == 0);
}

const Expr *under_signs(const Expr *expr, std::string &sign) {
    while (expr->kind == ExprKind::Paren || (expr->kind == ExprKind::Unary && (expr->op == "-" || expr->op == "+"))) {
        sign = expr->kind == ExprKind::Unary && expr->op == "-" ? (sign.empty() ? "-" : "") : sign;
        expr = expr->lhs;
    }

    return expr;
}

const Expr *adoptable_literal(const Expr *expr) {
    std::string sign;
    const Expr *literal = under_signs(expr, sign);

    // A `long double` literal converts as its type does, and a decimal-floating one has a type Cove cannot tell; C
    // negates an unsigned one modulo its range, so `-2u` is no -2.
    bool negated_unsigned = sign == "-" && literal->sem->kind == SemKind::Builtin &&
                            is_unsigned_builtin(literal->sem->builtin);
    bool number = (literal->kind == ExprKind::IntLiteral && !negated_unsigned) ||
                  (literal->kind == ExprKind::FloatLiteral && is_float_or_double(literal->sem));

    return number ? literal : nullptr;
}

bool report_no_value(const Expr *leaf, ConstantValue::State state, const std::string &value) {
    if (state == ConstantValue::State::Undefined) {
        error(leaf->loc, value + " has no value: C leaves an overflow, a division by zero and a shift by a negative "
                                 "count or by the width or more undefined (spec 7.13)");
    } else if (state == ConstantValue::State::Implementation) {
        error(leaf->loc, value + " has a value C leaves to the implementation: a conversion to a signed type that does "
                                 "not hold the value and a right shift of a negative value are implementation-defined "
                                 "(spec 7.13)");
    } else {
        return false;
    }

    return true;
}

/**
 * Check `arg`, the value `names` names, against `param`, the type of its [[exact]] parameter (spec 7.13), or of the
 * parameter it is the default of (spec 7.15), at each leaf: a constant of the parameter's own kind, a constant its type
 * holds exactly, the same type, or an object pointer for a `void *` pass; anything else converts and is an error, as is
 * a leaf Cove cannot judge.
 */
void Checker::check_exact_argument(const Expr *arg, const SemType *param, const ExactNames &names) {
    const Expr *leaf = strip_parens(arg);

    if (leaf->kind == ExprKind::Conditional) {
        check_exact_branches(leaf, param, names);

        return;
    }

    const SemType *to = _types.without_quals(param);
    const SemType *from = _types.without_quals(_types.decayed(leaf->sem));

    if (to->kind == SemKind::Param || from->kind == SemKind::Param) {
        check_adopted_literal(leaf, param, names);

        return;
    }

    // A constant of the parameter's own kind: `nullptr`, a character constant, an enumerator of its enum.
    const NamePath &name = leaf->name;
    const Enumerator *enumerator = leaf->kind != ExprKind::Name ? nullptr
                                   : name.to.sym() != nullptr   ? name.to.sym()->enumerator
                                                                : name.to.enumerator();
    bool character = leaf->kind == ExprKind::CharLiteral && single_character(leaf->text).has_value();

    if ((leaf->kind == ExprKind::NullptrLiteral && to->kind == SemKind::Pointer) ||
        (character && to->kind == SemKind::Builtin && to->builtin == BuiltinKind::Char) ||
        (enumerator != nullptr && same_type(lower_tag(enumerator->owner), to)) ||
        (leaf->kind == ExprKind::Name && name.to.c_name() != nullptr && name.to.c_name()->enum_type != nullptr &&
         same_type(name.to.c_name()->enum_type, to))) {
        return;
    }

    if (fits_as_constant(leaf, to, names)) {
        return;
    }

    // A type Cove cannot tell, with its reason; nothing for the silent unknown, whose error was reported (spec 2.4).
    const SemType *untold = is_unknown(from) ? from : is_unknown(to) ? to : nullptr;

    if (untold != nullptr) {
        if (!untold->reason.empty()) {
            report_cannot_tell(leaf, names, (untold == from ? "the " + names.noun : std::string("the parameter")) +
                                                "'s type (" + untold->reason + ")");
        }

        return;
    }

    if (matches_exactly(from, to) || (is_object_pointer(from) && to->kind == SemKind::Pointer && is_void(to->base))) {
        check_conversion(param, leaf->sem, leaf->loc);  // of the qualifiers, a `T *`'s argument's included

        return;
    }

    // An array does not decay where a slice is the target (spec 7.14), so it is spelled as written there.
    const SemType *spelled = slice_element(to) != nullptr ? _types.without_quals(leaf->sem) : from;
    error(leaf->loc, names.value + " has type '" + describe_type(spelled) + "', and " + names.parameter + " of type '" +
                         describe_type(to) + "' takes no conversion" + names.fix + " (spec 7.13)");
}

/**
 * True if Cove sees that clang converts the number `scalar` to a vector's lanes of type `lane` by itself (spec 7.11):
 * one of that type or a narrower one whose every value it holds, or a constant whose value it holds. False also where
 * only clang tells: it goes by the rank of integers, not of an enum, and folds more than Cove knows as constants.
 */
bool Checker::fits_lanes(const Expr *scalar, const SemType *lane) {
    const SemType *type = _types.without_quals(scalar->sem);
    std::string sign;
    const Expr *literal = under_signs(scalar, sign);

    if (literal->kind == ExprKind::FloatLiteral && is_float_or_double(type)) {
        return is_float_or_double(lane) && fits_floating(literal->text, lane);
    }

    size_t bytes = lane_bytes(type);  // 0 for a type of no lane, as `bitint(40)`, which clang ranks otherwise
    ConstantValue value = bytes != 0 ? constant_value(scalar) : ConstantValue{};

    return same_type(type, lane) || (value.state == ConstantValue::State::Known && holds_integer(lane, value.value)) ||
           (bytes != 0 && bytes < lane_bytes(lane) && holds_every_value(lane, type));
}

/**
 * Check `leaf`, the value `names` names, against `param`, a parameter's type, when either is a type parameter: a
 * floating literal it adopted only if `float`, which the type parameter may be, holds it exactly (spec 7.13, 8.4);
 * else as a conversion (spec 8.4).
 */
void Checker::check_adopted_literal(const Expr *leaf, const SemType *param, const ExactNames &names) {
    std::string sign;
    const Expr *literal = under_signs(leaf, sign);
    bool adopted = literal->kind == ExprKind::FloatLiteral && is_float_param(literal->sem);

    if (adopted && !fits_floating(literal->text, _types.builtin(BuiltinKind::Float))) {
        error(leaf->loc, names.value + " is the constant " + sign + std::string(literal->text) +
                             ", which 'float' does not hold exactly, so neither does " + names.parameter +
                             " of type '" + describe_type(param) + "' in the copy for 'float'" + names.fix +
                             " (spec 7.13, 8.4)");
    } else {
        check_type_parameter_conversion(param, leaf->sem, leaf->loc);
    }
}

/**
 * Check each branch of the `?:` `leaf` as its own leaf (check_exact_argument), once the `?:` has converted it to its own
 * type (C23 6.5.16) without changing its value: a constant that type holds, or a branch of a type whose every value it
 * holds. The type is C's usual arithmetic type of the branches, an enum computing as its underlying type (spec 7.4).
 */
void Checker::check_exact_branches(const Expr *leaf, const SemType *param, const ExactNames &names) {
    const SemType *common = _types.without_quals(_types.decayed(leaf->sem));

    for (const Expr *branch : {leaf->lhs, leaf->rhs}) {
        const SemType *type = _types.without_quals(_types.decayed(branch->sem));
        const SemType *as = is_arithmetic(type) ? integer_type_of(type) : type;  // an enum by its underlying type
        ConstantValue value = constant_value(branch);
        bool known = value.state == ConstantValue::State::Known;
        bool kept = !is_arithmetic(common) || is_unknown(type) || same_type(type, common) ||
                    (value.state != ConstantValue::State::None && !known) ||
                    (known ? holds_integer(common, value.value) : holds_every_value(common, is_unknown(as) ? type : as));

        if (kept) {
            check_exact_argument(branch, param, names);
        } else {
            std::string shown = value.state == ConstantValue::State::Known
                                    ? ", the constant " + decimal_text(value.value) + ","
                                    : " of type '" + describe_type(type) + "'";
            error(strip_parens(branch)->loc, names.value + " has a branch" + shown + " that its '?:' converts to '" +
                                                 describe_type(common) + "'" + names.fix + " (spec 7.13)");
        }
    }
}

/**
 * The type Cove cannot tell, with its reason, of the constant `name`, or of the enum of a constant the macro `name`
 * references, as an enum's whose values clang truncates (spec 7.4); else null.
 */
const SemType *Checker::untold_constant_type(const Expr *name) {
    const CName *c = name->name.to.c_name();
    const Module *module = spelling_module(name->name.loc());
    std::vector<const SemType *> types{name->sem};

    for (const std::string &key : c != nullptr ? c->references : std::vector<std::string>{}) {
        const CName *constant = module != nullptr ? c_meaning(*module, key).value.name : nullptr;
        types.push_back(constant != nullptr ? constant->enum_type : nullptr);
    }

    auto untold = [](const SemType *type) { return type != nullptr && !integer_type_of(type)->reason.empty(); };
    auto found = std::ranges::find_if(types, untold);

    return found != types.end() ? integer_type_of(*found) : nullptr;
}

/**
 * Judge `leaf` by its value when `to` is an arithmetic built-in type and `leaf` a constant (spec 7.13): a floating
 * literal, under unary `+` and `-`, for a floating `to`, or an integer constant Cove evaluates. Reports a constant `to`
 * does not hold exactly, and one without a value: undefined, implementation-defined, or one Cove cannot tell unless
 * it has `to`'s own type. `names` gives the names the messages print.
 *
 * @returns true when the leaf was judged, so no other rule applies; false for a leaf that is no such constant.
 */
bool Checker::fits_as_constant(const Expr *leaf, const SemType *to, const ExactNames &names) {
    bool real = is_arithmetic(to) && !is_integer(to) && !is_complex(to);

    if (to->kind != SemKind::Builtin || (!is_integer(to) && !real)) {
        return false;
    }

    std::string sign;
    const Expr *literal = under_signs(leaf, sign);

    // A decimal-float literal has unknown type and no value, so the type rule says Cove cannot tell, and a `long
    // double` one converts to a narrower type, as the type rule says too.
    bool long_double = literal->kind == ExprKind::FloatLiteral && !is_unknown(literal->sem) &&
                       literal->sem->builtin == BuiltinKind::LongDouble && to->builtin != BuiltinKind::LongDouble;

    if (literal->kind == ExprKind::FloatLiteral && real && !is_unknown(literal->sem) && !long_double) {
        if (!fits_floating(literal->text, to)) {
            report_unheld_constant(leaf, to, names, sign + std::string(literal->text));
        }

        return true;
    }

    ConstantValue value = long_double ? ConstantValue{} : constant_value(leaf);
    using State = ConstantValue::State;
    // A constant whose type Cove cannot tell, as an enum's whose values clang truncates, may not hold its value.
    const SemType *untold = value.state != State::None ? untold_constant_type(literal) : nullptr;

    if (untold != nullptr) {
        report_cannot_tell(leaf, names, "the " + names.noun + "'s type (" + untold->reason + ")");
    } else if (value.state == State::Unevaluated) {
        // One of the parameter's own type converts to nothing, whatever its value (rule 3).
        if (!same_type(_types.without_quals(leaf->sem), to)) {
            report_cannot_tell(leaf, names, "the " + names.noun + "'s value, which depends on what Cove does not "
                                                                  "evaluate");
        }
    } else if (value.state == State::Known && !holds_integer(to, value.value)) {
        report_unheld_constant(leaf, to, names, decimal_text(value.value));
    } else {
        report_no_value(leaf, value.state, names.value);
    }

    return value.state != State::None;
}

} // namespace cove
