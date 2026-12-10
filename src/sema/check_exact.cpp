// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// [[exact]] parameters (spec 7.13): the argument of one takes no implicit conversion. It must have the parameter's type,
// or be a constant the parameter's type holds exactly; parentheses are looked through, and each branch of `?:` is
// judged on its own, after the `?:` converts it to its type without changing its value.

#include <cctype>
#include <cstdlib>
#include <string>

#include "sema/check_internal.h"
#include "support/diag.h"

namespace cove {

namespace {

/**
 * True if the real floating type `to` holds the value of the floating literal `text` exactly, negated or not (spec
 * 7.13): a `float` literal fits every real floating type, a `double` one `double` and `long double`, and `float` when
 * its value survives the round trip. A `long double` literal reaches here only for a `long double` `to`.
 */
bool fits_floating(const std::string &text, const SemType *to) {
    std::string digits = text;
    std::erase(digits, '\'');  // C23's digit separators
    char suffix = static_cast<char>(std::tolower(static_cast<unsigned char>(digits.back())));
    bool hex = digits.size() > 1 && (digits[1] == 'x' || digits[1] == 'X');

    // A hexadecimal literal's `f` is a digit; its suffix comes after the exponent `p`.
    if (suffix == 'l' || (suffix == 'f' && (!hex || digits.find_first_of("pP") < digits.size() - 1))) {
        digits.pop_back();
    } else {
        suffix = 'd';
    }

    if (suffix != 'd' || to->builtin == BuiltinKind::LongDouble) {
        return true;
    }

    // strtod reads the C locale, whose decimal point is `.`, as Cove never calls setlocale.
    double real = std::strtod(digits.c_str(), nullptr);

    return to->builtin == BuiltinKind::Double || static_cast<double>(static_cast<float>(real)) == real;
}

/** An argument as the messages name it: `argument 2 of 'same'`. */
std::string argument_text(size_t position, const std::string &callee) {
    return "argument " + std::to_string(position) + " of '" + callee + "'";
}

/** Report that Cove cannot tell whether `argument`, at `leaf`, converts, since it does not know `what` (spec 7.13). */
void report_cannot_tell(const Expr *leaf, const std::string &argument, const std::string &what) {
    error(leaf->loc, "cannot tell whether " + argument + " converts to its [[exact]] parameter, since Cove does not "
                     "know " + what + "; cast the argument to the type it should have (spec 7.13)");
}

/** Report that `argument`, the constant `shown` at `leaf`, is a value that `to` does not hold exactly (spec 7.13). */
void report_unheld_constant(const Expr *leaf, const SemType *to, const std::string &argument, const std::string &shown) {
    error(leaf->loc, argument + " is the constant " + shown + ", which its [[exact]] parameter of type '" +
                         describe_type(to) + "' does not hold exactly on every 64-bit target (spec 7.13)");
}

/** True for a pointer to an object type. */
bool is_object_pointer(const SemType *type) {
    return type->kind == SemKind::Pointer && type->base->kind != SemKind::Function;
}

} // namespace

/**
 * Check `arg`, the argument at `position` of a call of `callee`, against `param`, the type of its [[exact]] parameter
 * (spec 7.13), at each leaf: a constant of the parameter's own kind, a constant its type holds exactly, the same type,
 * or an object pointer for a `void *` pass; anything else converts and is an error, as is a leaf Cove cannot judge.
 */
void Checker::check_exact_argument(const Expr *arg, const SemType *param, size_t position, const std::string &callee) {
    const Expr *leaf = strip_parens(arg);
    std::string argument = argument_text(position, callee);

    if (leaf->kind == ExprKind::Conditional) {
        check_exact_branches(leaf, param, position, callee);

        return;
    }

    const SemType *to = _types.without_quals(param);
    const SemType *from = _types.without_quals(_types.decayed(leaf->sem));

    if (to->kind == SemKind::Param || from->kind == SemKind::Param) {
        check_type_parameter_conversion(param, leaf->sem, leaf->loc);

        return;
    }

    // A constant of the parameter's own kind: `nullptr`, a character constant, an enumerator of its enum.
    const NamePath &name = leaf->name;
    const Enumerator *enumerator = leaf->kind != ExprKind::Name ? nullptr
                                   : name.sym != nullptr        ? name.sym->enumerator
                                                                : name.local.enumerator;
    bool character = leaf->kind == ExprKind::CharLiteral && single_character(leaf->text).has_value();

    if ((leaf->kind == ExprKind::NullptrLiteral && to->kind == SemKind::Pointer) ||
        (character && to->kind == SemKind::Builtin && to->builtin == BuiltinKind::Char) ||
        (enumerator != nullptr && same_type(lower_tag(enumerator->owner), to)) ||
        (leaf->kind == ExprKind::Name && name.c_decl != nullptr && name.c_decl->enum_type != nullptr &&
         same_type(name.c_decl->enum_type, to))) {
        return;
    }

    if (fits_as_constant(leaf, to, argument)) {
        return;
    }

    // A type Cove cannot tell, with its reason; nothing for the silent unknown, whose error was reported (spec 2.4).
    const SemType *untold = is_unknown(from) ? from : is_unknown(to) ? to : nullptr;

    if (untold != nullptr) {
        if (!untold->reason.empty()) {
            report_cannot_tell(leaf, argument, std::string(untold == from ? "the argument's type" : "the parameter's type") +
                                                   " (" + untold->reason + ")");
        }

        return;
    }

    if (same_type(from, to) || (is_object_pointer(from) && to->kind == SemKind::Pointer && is_void(to->base))) {
        return;
    }

    // An array does not decay where a slice is the target (spec 7.14), so it is spelled as written there.
    const SemType *spelled = slice_element(to) != nullptr ? _types.without_quals(leaf->sem) : from;
    error(leaf->loc, argument + " has type '" + describe_type(spelled) + "', and its [[exact]] parameter of type '" +
                         describe_type(to) + "' takes no conversion (spec 7.13)");
}

/**
 * Check each branch of the `?:` `leaf` as its own leaf (check_exact_argument), once the `?:` has converted it to its own
 * type (C23 6.5.15) without changing its value: a constant that type holds, or a branch of a type whose every value it
 * holds. The type is C's usual arithmetic type of the branches, an enum computing as its underlying type (spec 7.4).
 */
void Checker::check_exact_branches(const Expr *leaf, const SemType *param, size_t position, const std::string &callee) {
    std::string argument = argument_text(position, callee);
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
            check_exact_argument(branch, param, position, callee);
        } else {
            std::string shown = value.state == ConstantValue::State::Known
                                    ? ", the constant " + decimal_text(value.value) + ","
                                    : " of type '" + describe_type(type) + "'";
            error(strip_parens(branch)->loc, argument + " has a branch" + shown + " that its '?:' converts to '" +
                                                 describe_type(common) + "' (spec 7.13)");
        }
    }
}

/**
 * The type Cove cannot tell, with its reason, of the constant `name`, or of the enum of a constant the macro `name`
 * references, as an enum's whose values clang truncates (spec 7.4); else null.
 */
const SemType *Checker::untold_constant_type(const Expr *name) {
    const CName *c = name->name.c_decl;
    const Module *module = spelling_module(name->name);
    std::vector<const SemType *> types{name->sem};

    for (const std::string &key : c != nullptr && module != nullptr ? c->references : std::vector<std::string>{}) {
        const CDeclarations *entry = find_in_c_file(*module, key).entry;
        types.push_back(entry != nullptr && entry->values.contains(key) ? entry->values.at(key).enum_type : nullptr);
    }

    auto untold = [](const SemType *type) { return type != nullptr && !integer_type_of(type)->reason.empty(); };
    auto found = std::ranges::find_if(types, untold);

    return found != types.end() ? integer_type_of(*found) : nullptr;
}

/**
 * Judge `leaf` by its value when `to` is an arithmetic built-in type and `leaf` a constant (spec 7.13): a floating
 * literal, under unary `+` and `-`, for a floating `to`, or an integer constant Cove evaluates. Reports a constant `to`
 * does not hold exactly, and one without a value: undefined, implementation-defined, or one Cove cannot tell. `argument`
 * names the argument in messages.
 *
 * @returns true when the leaf was judged, so no other rule applies; false for a leaf that is no such constant.
 */
bool Checker::fits_as_constant(const Expr *leaf, const SemType *to, const std::string &argument) {
    bool real = is_arithmetic(to) && !is_integer(to) && !is_complex(to);

    if (to->kind != SemKind::Builtin || (!is_integer(to) && !real)) {
        return false;
    }

    std::string sign;
    const Expr *literal = leaf;

    while (literal->kind == ExprKind::Paren ||
           (literal->kind == ExprKind::Unary && (literal->op == "+" || literal->op == "-"))) {
        sign = literal->kind == ExprKind::Unary && literal->op == "-" ? (sign.empty() ? "-" : "") : sign;
        literal = literal->lhs;
    }

    // A decimal-float literal has unknown type and no value, so the type rule says Cove cannot tell, and a `long
    // double` one converts to a narrower type, as the type rule says too.
    bool long_double = literal->kind == ExprKind::FloatLiteral && !is_unknown(literal->sem) &&
                       literal->sem->builtin == BuiltinKind::LongDouble && to->builtin != BuiltinKind::LongDouble;

    if (literal->kind == ExprKind::FloatLiteral && real && !is_unknown(literal->sem) && !long_double) {
        if (!fits_floating(literal->text, to)) {
            report_unheld_constant(leaf, to, argument, sign + literal->text);
        }

        return true;
    }

    ConstantValue value = long_double ? ConstantValue{} : constant_value(leaf);
    using State = ConstantValue::State;
    // A constant whose type Cove cannot tell, as an enum's whose values clang truncates, may not hold its value.
    const SemType *untold = value.state != State::None ? untold_constant_type(literal) : nullptr;

    if (untold != nullptr) {
        report_cannot_tell(leaf, argument, "the argument's type (" + untold->reason + ")");
    } else if (value.state == State::Unevaluated) {
        report_cannot_tell(leaf, argument, "the argument's value, which depends on what Cove does not evaluate");
    } else if (value.state == State::Undefined) {
        error(leaf->loc, argument + " has no value: C leaves an overflow, a division by zero and a shift by a negative "
                                    "count or by the width or more undefined (spec 7.13)");
    } else if (value.state == State::Implementation) {
        error(leaf->loc, argument + " has a value C leaves to the implementation: a conversion to a signed type that "
                                    "does not hold the value and a right shift of a negative value are "
                                    "implementation-defined (spec 7.13)");
    } else if (value.state == State::Known && !holds_integer(to, value.value)) {
        report_unheld_constant(leaf, to, argument, decimal_text(value.value));
    }

    return value.state != State::None;
}

} // namespace cove
