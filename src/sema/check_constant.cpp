// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The values of integer constant expressions (C23 6.6), where the checker can know them exactly (spec 7.13): literals,
// enumerators, `constexpr` objects, C names with a value, and arithmetic over those. They judge the arguments of
// `[[exact]]` parameters, index designators (spec 5.5) and vector lanes (spec 7.11), and what keeps an array length from
// being one (spec 7.1).

#include <bit>
#include <cctype>
#include <charconv>
#include <limits>
#include <string_view>

#include "sema/check_internal.h"
#include "support/diag.h"

namespace cove {

namespace {

using State = ConstantValue::State;

/** The magnitude of a WideInt, which also holds the bits of an unsigned 128-bit value. */
__extension__ typedef unsigned __int128 WideBits;

/** The width beyond which an integer type holds every WideInt that is not negative: `__int128`'s, the widest. */
constexpr uint32_t WIDE_BITS = 128;

/** A known value of type `type`. */
ConstantValue known(WideInt value, const SemType *type) {
    return ConstantValue{.state = State::Known, .value = value, .type = type};
}

/** A constant without a value Cove can give, for `why`: Undefined, Implementation or Unevaluated. */
ConstantValue without_value(State why) {
    return ConstantValue{.state = why};
}

/** `bits` modulo 2 to `width`, an unsigned type's (C23 6.3.1.3). */
WideBits wrapped_bits(WideBits bits, uint32_t width) {
    return width >= WIDE_BITS ? bits : bits & ((WideBits{1} << width) - 1);
}

/**
 * `bits`, a value's bits modulo 2 to the 128, converted to `type` (C23 6.3.1.2, 6.3.1.3): `bool` gives `bits != 0`, an
 * unsigned type wraps them modulo 2 to its width, a signed type keeps the value `value` when it holds it, and is
 * Implementation otherwise, as C leaves that conversion to the implementation.
 *
 * @param as - the integer type the conversion follows (integer_type_of): `type` itself, or an enum's underlying type;
 *     unknown for an enum whose underlying type Cove cannot tell (spec 7.4), which makes the value Unevaluated.
 */
ConstantValue fit_bits(WideInt value, WideBits bits, const SemType *type, const SemType *as) {
    if (is_unknown(as)) {
        return without_value(State::Unevaluated);
    }

    if (!is_unsigned_builtin(as->builtin)) {
        return holds_integer(as, value) ? known(value, type) : without_value(State::Implementation);
    }

    if (as->builtin == BuiltinKind::Bool) {
        return known(bits != 0 ? 1 : 0, type);
    }

    uint32_t width = integer_width(as);
    WideBits wrapped = wrapped_bits(bits, width);

    // A 128-bit value at or above 2 to the 127 is one that WideInt cannot hold.
    return width < WIDE_BITS || wrapped >> (WIDE_BITS - 1) == 0 ? known(static_cast<WideInt>(wrapped), type)
                                                                 : without_value(State::Unevaluated);
}

/** `value` converted to `type`, as fit_bits converts it. */
ConstantValue fit(WideInt value, const SemType *type, const SemType *as) {
    return fit_bits(value, static_cast<WideBits>(value), type, as);
}

/**
 * `a << b` or `a >> b` in `type`, `a`'s promoted type (C23 6.5.7): Undefined for a count that is negative or not below
 * the width, a left shift of a negative value, and one whose result a signed `type` does not hold; Implementation for
 * a right shift of a negative value.
 */
ConstantValue shift(const std::string &op, WideInt a, WideInt b, const SemType *type) {
    uint32_t width = integer_width(type);

    if (b < 0 || b >= width || a < 0) {
        return without_value(b >= 0 && b < width && op == ">>" ? State::Implementation : State::Undefined);
    }

    auto count = static_cast<uint32_t>(b);

    if (op == ">>") {
        return known(a >> count, type);
    }

    // An unsigned result wraps; a signed one must hold `a` times 2 to the count, below its sign bit.
    if (!is_unsigned_builtin(type->builtin) && (a >> (width - 1 - count)) != 0) {
        return without_value(State::Undefined);
    }

    WideBits bits = static_cast<WideBits>(a) << count;

    return fit_bits(static_cast<WideInt>(bits), bits, type, type);
}

/**
 * `a op b` for `op` one of `* / % + - & ^ |`, both converted to `type`, then the result fitted to it: an unsigned one
 * wraps, computed on the bits, which for an unsigned `type` `a` and `b` are, and a signed one `type` does not hold, or
 * a division by zero, is Undefined.
 */
ConstantValue arithmetic(const std::string &op, WideInt a, WideInt b, const SemType *type) {
    bool is_unsigned = is_unsigned_builtin(type->builtin);
    auto x = static_cast<WideBits>(a);
    auto y = static_cast<WideBits>(b);
    WideInt result = 0;
    bool overflow = false;

    if (op == "*") {
        overflow = __builtin_mul_overflow(a, b, &result);
        x *= y;
    } else if (op == "+") {
        overflow = __builtin_add_overflow(a, b, &result);
        x += y;
    } else if (op == "-") {
        overflow = __builtin_sub_overflow(a, b, &result);
        x -= y;
    } else if ((op == "/" || op == "%") && is_unsigned) {
        if (y == 0) {
            return without_value(State::Undefined);
        }

        x = op == "/" ? x / y : x % y;
    } else if (op == "/" || op == "%") {
        // A quotient a signed type does not hold, as INT_MIN / -1, is undefined, for `%` too (C23 6.5.5).
        bool unheld = b == -1 && (a == std::numeric_limits<WideInt>::min() || !holds_integer(type, -a));

        if (b == 0 || unheld) {
            return without_value(State::Undefined);
        }

        result = op == "/" ? a / b : a % b;
        x = static_cast<WideBits>(result);
    } else {
        result = op == "&" ? a & b : op == "^" ? a ^ b : a | b;
        x = static_cast<WideBits>(result);
    }

    if (is_unsigned) {
        return fit_bits(static_cast<WideInt>(x), x, type, type);
    }

    ConstantValue value = overflow ? without_value(State::Undefined) : fit(result, type, type);

    // A signed result the type does not hold is an overflow, which C leaves undefined.
    return value.state == State::Implementation ? without_value(State::Undefined) : value;
}

/**
 * `a op b` for `op` a comparison, `a` and `b` converted to their common type: 0 or 1. For an unsigned type they are its
 * bits, so they compare as unsigned.
 */
std::optional<bool> comparison(const std::string &op, WideInt a, WideInt b, bool is_unsigned) {
    auto less = [&](WideInt x, WideInt y) {
        return is_unsigned ? static_cast<WideBits>(x) < static_cast<WideBits>(y) : x < y;
    };

    if (op == "==" || op == "!=") {
        return (a == b) == (op == "==");
    }

    if (op == "<" || op == ">=") {
        return less(a, b) == (op == "<");
    }

    if (op == ">" || op == "<=") {
        return less(b, a) == (op == ">");
    }

    return std::nullopt;
}

/** C23's simple escape sequences (6.4.4.5) after the backslash, each followed by the byte it stands for. */
constexpr std::string_view SIMPLE_ESCAPES = "n\nt\tr\ra\ab\bf\fv\v\\\\''\"\"??";

/** The most digits an octal escape sequence has (C23 6.4.4.5). */
constexpr size_t OCTAL_ESCAPE_DIGITS = 3;

/** The base of an octal escape sequence's digits, and of a hexadecimal one's. */
constexpr int OCTAL = 8;
constexpr int HEXADECIMAL = 16;

/**
 * The character of `body`, a character constant's text between its quotes, at `at`, moving `at` past it (C23 6.4.4.5):
 * an escape sequence's value, simple, octal, hexadecimal or, when `universal`, `\u` or `\U`; else one UTF-8 sequence's
 * code point when `utf8`, else one byte. Nullopt for a malformed one.
 */
std::optional<uint32_t> next_character(std::string_view body, size_t &at, bool utf8, bool universal) {
    constexpr uint32_t ASCII_END = 0x80;            // the first byte that starts a longer UTF-8 sequence
    constexpr uint32_t BYTE_BITS = 0xFF;            // the bits of a byte, of which a lead byte's after its length count
    constexpr int PAYLOAD_BITS = 6;                 // a UTF-8 continuation byte's own bits: 10xxxxxx (RFC 3629)
    constexpr uint32_t PAYLOAD_MASK = 0x3F;
    constexpr std::string_view UNIVERSAL = "uU";    // `\u` takes 4 hexadecimal digits, `\U` 8 (C23 6.4.3)
    constexpr size_t SHORT_DIGITS = 4;

    if (body[at] != '\\') {
        auto lead = static_cast<unsigned char>(body[at]);
        int length = !utf8 || lead < ASCII_END ? 1 : std::countl_one(lead);  // a lead byte's 1 bits count its bytes
        uint32_t value = length == 1 ? lead : lead & (BYTE_BITS >> (length + 1));

        for (int k = 1; k < length; k++) {
            auto next = at + static_cast<size_t>(k);
            value = next < body.size() ? (value << PAYLOAD_BITS) | (static_cast<unsigned char>(body[next]) & PAYLOAD_MASK)
                                       : value;
        }

        at += static_cast<size_t>(length);

        return length >= 1 && at <= body.size() ? std::optional(value) : std::nullopt;
    }

    size_t simple = at + 1 < body.size() ? SIMPLE_ESCAPES.find(body[at + 1]) : std::string_view::npos;

    // A simple escape's letter is at an even place of SIMPLE_ESCAPES, its byte after it.
    if (simple != std::string_view::npos && simple % 2 == 0) {
        at += 2;

        return static_cast<uint32_t>(SIMPLE_ESCAPES[simple + 1]);
    }

    // `\x41` has its digits after `\x`, `\u00e9` four after `\u`, `\U` eight, `\101` up to three after `\`.
    char letter = at + 1 < body.size() ? body[at + 1] : '\0';
    bool hex = letter == 'x';
    bool wide = universal && UNIVERSAL.find(letter) != std::string_view::npos;
    size_t first = at + (hex || wide ? 2 : 1);
    size_t most = wide ? SHORT_DIGITS * (letter == 'U' ? 2 : 1) : hex ? body.size() : OCTAL_ESCAPE_DIGITS;
    size_t last = first;

    while (last < body.size() && last - first < most && std::isxdigit(static_cast<unsigned char>(body[last])) != 0 &&
           (hex || wide || (body[last] >= '0' && body[last] <= '7'))) {
        last++;
    }

    uint64_t value = 0;
    auto [end, status] = std::from_chars(body.data() + first, body.data() + last, value, hex || wide ? HEXADECIMAL : OCTAL);
    bool whole = status == std::errc{} && end == body.data() + last && last > first && (!wide || last - first == most);
    at = last;

    return whole && value <= UINT32_MAX ? std::optional(static_cast<uint32_t>(value)) : std::nullopt;
}

/** The text between the quotes of the character constant `text`, after its prefix; nullopt for none. */
std::optional<std::string_view> character_body(const std::string &text) {
    size_t open = text.find('\'');

    if (open == std::string::npos || text.size() < open + 3 || text.back() != '\'') {
        return std::nullopt;
    }

    return std::string_view(text).substr(open + 1, text.size() - open - 2);
}

} // namespace

std::optional<unsigned char> single_character(const std::string &text) {
    std::optional<std::string_view> body = text.starts_with('\'') ? character_body(text) : std::nullopt;
    size_t at = 0;
    auto character = body.has_value() ? next_character(*body, at, false, false) : std::nullopt;

    return character.has_value() && at == body->size() && *character <= UINT8_MAX
               ? std::optional(static_cast<unsigned char>(*character))
               : std::nullopt;
}

std::optional<uint32_t> prefixed_character(const std::string &text) {
    std::optional<std::string_view> body = !text.starts_with('\'') ? character_body(text) : std::nullopt;
    size_t at = 0;
    auto character = body.has_value() ? next_character(*body, at, true, true) : std::nullopt;

    return character.has_value() && at == body->size() ? character : std::nullopt;
}

/**
 * The operand of `length`, an array layer's length, that keeps it from being an integer constant expression, by C23
 * 6.6's operand rules and what each name is (spec 7.1): a literal, `sizeof`, `alignof`, an enumerator, a `constexpr`
 * object, a floating literal under a cast and a header macro with a value are constant, and an operator is as its
 * operands; a function-like macro's call, a name only the C compiler knows and a header macro Cove has no value for,
 * that is neither addressable nor has effects, cannot be told; anything else is not constant.
 */
LengthOperand Checker::length_operand(const Expr *length) {
    const Expr *e = length;
    bool constant = e == nullptr || e->kind == ExprKind::IntLiteral || e->kind == ExprKind::CharLiteral ||
                    e->kind == ExprKind::BoolLiteral || e->kind == ExprKind::SizeofExpr ||
                    e->kind == ExprKind::SizeofType || e->kind == ExprKind::AlignofType ||
                    (e->kind == ExprKind::Cast && e->lhs->kind == ExprKind::FloatLiteral);
    bool arithmetic = e != nullptr && (e->kind == ExprKind::Paren || e->kind == ExprKind::Cast ||
                                       e->kind == ExprKind::Binary || e->kind == ExprKind::Conditional ||
                                       (e->kind == ExprKind::Unary && e->op != "&" && e->op != "*" && e->op != "++" &&
                                        e->op != "--"));

    for (const Expr *operand : constant || !arithmetic ? std::array<const Expr *, 3>{}
                                                       : std::array<const Expr *, 3>{e->cond, e->lhs, e->rhs}) {
        if (LengthOperand found = operand != nullptr ? length_operand(operand) : LengthOperand{}; found.operand) {
            return found;
        }
    }

    const Expr *callee = e != nullptr && e->kind == ExprKind::Call ? e->lhs : nullptr;
    const Expr *named = callee != nullptr ? callee : e;
    const NamePath *path = named != nullptr && named->kind == ExprKind::Name ? &named->name : nullptr;
    const Symbol *sym = path != nullptr ? path->sym : nullptr;
    const CName *c = path != nullptr && sym == nullptr && path->expansion_locals.empty() ? path->c_decl : nullptr;
    const Decl *decl = sym != nullptr && sym->kind == SymbolKind::Variable ? sym->decl
                       : path != nullptr                                   ? path->local.decl
                                                                           : nullptr;
    bool by_name = callee == nullptr && path != nullptr;
    bool enumerator = by_name && ((sym != nullptr && sym->enumerator != nullptr) || path->local.enumerator != nullptr);
    bool constexpr_object = by_name && decl != nullptr && (decl->group->storage & STORAGE_CONSTEXPR) != 0;
    bool valued = by_name && c != nullptr && (c->kind == CKind::Constant || c->constant.has_value());

    if (constant || arithmetic || enumerator || constexpr_object || valued) {
        return {};
    }

    // A macro call, a name only the C compiler knows, as `__builtin_…`, or a header macro Cove has no value for.
    bool unbound = path != nullptr && sym == nullptr && path->local == LocalRef{} && path->c_decl == nullptr;
    bool macro = c != nullptr && c->kind == CKind::Macro && (callee != nullptr || (!c->addressable && !c->effects));

    return {e, unbound || macro};
}

/**
 * Report the array `array` when it has a variable length, `[*]` or a length that is no integer constant expression
 * (length_operand), which Cove does not support; warn where Cove cannot tell (spec 7.1).
 */
void Checker::check_array_length(const Type &array) {
    LengthOperand found = length_operand(array.array_size);
    const Expr *e = found.operand;
    bool call = e != nullptr && e->kind == ExprKind::Call && e->close.file != nullptr;
    uint32_t from = call ? e->lhs->loc.offset : 0;
    std::string source = call ? e->loc.file->text.substr(from, e->close.offset + 1 - from) : "";
    std::string text = e != nullptr && e->kind == ExprKind::Name ? e->name.spelling() : source;

    if (array.star_loc.file != nullptr) {
        error(array.star_loc, "'[*]' declares a variable-length array, which Cove does not support: write a pointer "
                              "(spec 7.1)");
    } else if (e != nullptr && found.cannot_tell) {
        bool called = e->kind == ExprKind::Call;
        std::string why = (called ? e->lhs : e)->name.c_decl != nullptr
                              ? std::string("it does not evaluate the macro ") + (called ? "call '" : "'") + text + "'"
                              : "'" + text + "' " + (called ? "calls" : "is") + " a name only the C compiler knows";
        warning(e->loc, "Cove cannot tell whether this array's length is a constant, as " + why + ", so whether the "
                        "array has a variable length, which Cove does not support: name the length with an enum "
                        "constant, as 'enum { N = " + text + " };', which the C compiler checks (spec 7.1)");
    } else if (e != nullptr) {
        error(e->loc, (text.empty() ? "this operand" : "'" + text + "'") + " keeps this array's length from being a "
                      "constant, so the array would have a variable length, which Cove does not support: give a "
                      "constant length, allocate the array, or for a parameter write a pointer, as 'int *a' (spec "
                      "7.1)");
    }
}

/** The value of `expr`, an array size or index, when Cove computes it and it is not negative; else nullopt. */
std::optional<uint64_t> Checker::constant_count(const Expr *expr) {
    ConstantValue value = constant_value(expr);
    bool known = value.state == ConstantValue::State::Known && value.value >= 0 && value.value <= UINT64_MAX;

    return known ? std::optional(static_cast<uint64_t>(value.value)) : std::nullopt;
}

/**
 * The value of an integer constant expression as C23 6.6 defines it, by the rows of spec 7.13: Known with its value and
 * type, None when it is no constant Cove evaluates, else why it has no value Cove can give (ConstantValue::State). An
 * operand that is None makes the whole None, else the first operand without a value gives the whole its reason.
 */
ConstantValue Checker::constant_value(const Expr *expr) {
    if (expr == nullptr) {
        return {};
    }

    if (expr->kind == ExprKind::Paren) {
        return constant_value(expr->lhs);
    }

    if (expr->kind == ExprKind::IntLiteral) {
        std::optional<uint64_t> value = integer_literal_value(expr->text);
        const SemType *type = integer_literal_type(expr->text);

        return value.has_value() && !is_unknown(type) ? known(*value, type) : ConstantValue{};
    }

    if (expr->kind == ExprKind::BoolLiteral) {
        return known(expr->text == "true" ? 1 : 0, _types.builtin(BuiltinKind::Bool));
    }

    // A character constant's value depends on char's sign above 127 (C23 6.4.4.5).
    std::optional<unsigned char> byte = expr->kind == ExprKind::CharLiteral ? single_character(expr->text)
                                                                             : std::nullopt;

    if (byte.has_value()) {
        return *byte <= INT8_MAX ? known(*byte, _types.builtin(BuiltinKind::Int)) : ConstantValue{};
    }

    if (expr->kind == ExprKind::CharLiteral && !expr->text.starts_with('\'')) {
        return prefixed_constant(expr->text);
    }

    if (expr->kind == ExprKind::Name) {
        return named_constant(expr->name);
    }

    if (expr->kind == ExprKind::Cast) {
        return cast_constant(expr);
    }

    if (expr->kind == ExprKind::Unary) {
        return unary_constant(expr);
    }

    return expr->kind == ExprKind::Binary ? binary_constant(expr) : ConstantValue{};
}

/**
 * The value of a prefixed character constant `text` (C23 6.4.4.5), of the type libclang gives it: the code point of its
 * one character, the only one the lexer takes (spec 7.1), when the type holds it.
 */
ConstantValue Checker::prefixed_constant(const std::string &text) {
    std::optional<uint32_t> character = prefixed_character(text);
    const SemType *type = _types.without_quals(prefixed_character_type(text));

    if (!character.has_value()) {
        return ConstantValue{};
    }

    return is_integer(type) && holds_integer(type, *character) ? known(*character, type) : ConstantValue{};
}

/**
 * The value of the name `path` binds (spec 7.13): an enumerator's, a `constexpr` object's initializer converted to its
 * type, a C name's that libclang gave; None for anything else, and for a `constexpr` object while its own initializer
 * is being evaluated.
 */
ConstantValue Checker::named_constant(const NamePath &path) {
    const Enumerator *enumerator = path.sym != nullptr ? path.sym->enumerator : path.local.enumerator;

    if (enumerator != nullptr) {
        return enumerator_value(*enumerator);
    }

    const Decl *decl = path.sym != nullptr && path.sym->kind == SymbolKind::Variable
                           ? (path.sym->definition != nullptr ? path.sym->definition : path.sym->decl)
                           : path.local.decl;
    bool constexpr_object = decl != nullptr && decl->group != nullptr &&
                            (decl->group->storage & STORAGE_CONSTEXPR) != 0 && decl->init != nullptr &&
                            !decl->init->is_list;

    if (constexpr_object && _constants_in_progress.insert(decl).second) {
        ConstantValue value = constant_value(decl->init->expr);
        _constants_in_progress.erase(decl);
        const SemType *type = _types.without_quals(decl_type(decl));

        if (!is_integer(type) || value.state != State::Known) {
            return is_integer(type) ? value : ConstantValue{};
        }

        return fit(value.value, type, integer_type_of(type));
    }

    // A macro whose expansion names a local is typed with it where it is used (expansion_type), as its value is.
    const CName *c = path.expansion_locals.empty() ? path.c_decl : nullptr;

    return c != nullptr && c->constant.has_value() ? known(*c->constant, _types.without_quals(c_value_type(path)))
                                                   : ConstantValue{};
}

/**
 * `(T)e` with `T` an integer type: `e`'s value converted to T (C23 6.3.1.3). None for any other type, and for an `e`
 * whose value Cove does not evaluate, as the cast gives the result its type, which then decides; an `e` without a value
 * in C keeps its reason.
 */
ConstantValue Checker::cast_constant(const Expr *expr) {
    const SemType *type = _types.without_quals(lower_type(expr->type));
    ConstantValue value = constant_value(expr->lhs);

    if (!is_integer(type) || value.state != State::Known) {
        bool kept = is_integer(type) && (value.state == State::Undefined || value.state == State::Implementation);

        return kept ? value : ConstantValue{};
    }

    ConstantValue cast = fit(value.value, type, integer_type_of(type));

    // A result WideInt cannot hold, as `(unsigned __int128)-1`, has the cast's type, which then decides; a cast to an
    // enum whose underlying type Cove cannot tell has a value it cannot tell (spec 7.4).
    return cast.state == State::Unevaluated && !is_unknown(integer_type_of(type)) ? ConstantValue{} : cast;
}

/** `+e`, `-e` or `~e` on e's promoted type, `!e` on whether e is 0 (C23 6.5.3.3); None for any other prefix. */
ConstantValue Checker::unary_constant(const Expr *expr) {
    const std::string &op = expr->op;

    if (op != "+" && op != "-" && op != "~" && op != "!") {
        return {};
    }

    // `!e` asks only whether e is 0 (C23 6.5.3.3), so it takes e's value as it is, whatever type e computes as.
    ConstantValue operand = op == "!" ? constant_value(expr->lhs) : computing(constant_value(expr->lhs));

    if (operand.state != State::Known) {
        return operand;
    }

    if (op == "!") {
        return known(operand.value == 0 ? 1 : 0, _types.builtin(BuiltinKind::Int));
    }

    // Integer promotion keeps every value, and an enum's underlying type holds each of its values: the C compiler's
    // choice does, and check_tag reports a fixed one that does not. So the operand's value is the promoted one.
    const SemType *type = _types.promoted(operand.type);
    WideInt value = operand.value;

    // `-e` is `0 - e` and `~e` is `e ^ -1`, in the promoted type: an unsigned one wraps, a signed `-` may overflow.
    if (op == "+") {
        return known(value, type);
    }

    return op == "-" ? arithmetic("-", 0, value, type) : arithmetic("^", value, -1, type);
}

/**
 * `a && b` or `a || b`, on whether each value is 0, whatever type it computes as (C23 6.5.13, 6.5.14): `0 && e` and
 * `1 || e` do not evaluate `e`, which may then lack a value (C23 6.6), but not be no constant.
 */
ConstantValue Checker::logical_constant(const Expr *expr) {
    ConstantValue a = constant_value(expr->lhs);
    ConstantValue b = constant_value(expr->rhs);
    bool is_and = expr->op == "&&";

    bool decided = a.state == State::Known && (is_and ? a.value == 0 : a.value != 0);

    if (decided && b.state != State::None) {
        return known(is_and ? 0 : 1, _types.builtin(BuiltinKind::Int));
    }

    if (a.state != State::Known || b.state != State::Known) {
        return a.state == State::None || b.state == State::None ? ConstantValue{} : a.state != State::Known ? a : b;
    }

    bool result = is_and ? a.value != 0 && b.value != 0 : a.value != 0 || b.value != 0;

    return known(result ? 1 : 0, _types.builtin(BuiltinKind::Int));
}

/**
 * `a op b` on the usual arithmetic type of both, or `a`'s promoted type for a shift (C23 6.5.5 to 6.5.14), `&&` and
 * `||` by logical_constant; None for a floating operand or any other operator.
 */
ConstantValue Checker::binary_constant(const Expr *expr) {
    const std::string &op = expr->op;

    if (op == "&&" || op == "||") {
        return logical_constant(expr);
    }

    ConstantValue a = computing(constant_value(expr->lhs));
    ConstantValue b = computing(constant_value(expr->rhs));

    if (a.state != State::Known || b.state != State::Known) {
        return a.state == State::None || b.state == State::None ? ConstantValue{} : a.state != State::Known ? a : b;
    }

    // `a`'s value is its promoted one, as for unary_constant.
    if (op == "<<" || op == ">>") {
        return shift(op, a.value, b.value, _types.promoted(a.type));
    }

    const SemType *type = _types.common_arithmetic(a.type, b.type);

    if (!is_integer(type)) {
        return {};
    }

    // Each operand is first converted to the common type, so `-1 < 0u` compares 4294967295 with 0. An unsigned type's
    // operands are its bits, which also stand for values from 2 to the 127 up; a signed type holds both values.
    bool is_unsigned = is_unsigned_builtin(type->builtin);
    auto converted = [&](WideInt value) {
        auto bits = wrapped_bits(static_cast<WideBits>(value), integer_width(type));

        return is_unsigned ? static_cast<WideInt>(bits) : value;
    };
    WideInt left = converted(a.value);
    WideInt right = converted(b.value);
    std::optional<bool> compared = comparison(op, left, right, is_unsigned);

    if (compared.has_value()) {
        return known(*compared ? 1 : 0, _types.builtin(BuiltinKind::Int));
    }

    return arithmetic(op, left, right, type);
}

/**
 * `value` with its type replaced by the integer type C computes with (integer_type_of), for the operand of an
 * arithmetic, bitwise, shift or comparison operator: an enum's underlying type. Unevaluated for an enum whose
 * underlying type Cove cannot tell, a constant whose type it cannot tell, and a type wider than WideInt.
 */
ConstantValue Checker::computing(ConstantValue value) {
    if (value.state != State::Known) {
        return value;
    }

    value.type = integer_type_of(value.type);

    // The unknown type of a constant the C compiler could not be asked about is no integer type, and arithmetic on a
    // `_BitInt(N)` wider than WideInt is beyond what Cove computes.
    if (value.type == nullptr || !is_integer(value.type) || integer_width(value.type) > WIDE_BITS) {
        return without_value(State::Unevaluated);
    }

    return value;
}

/**
 * The values of `tag`'s enumerators in order (spec 7.13), built once: one with `= e` takes `e`'s, which may name an
 * enumerator before it, the first without takes 0, and each later one the previous plus 1. A value C requires but Cove
 * does not evaluate, as `sizeof(int)`, is Unevaluated, and the implicit values after one without a value keep its
 * reason.
 */
const std::vector<ConstantValue> &Checker::enum_values(const TagDecl &tag) {
    auto found = _enum_values.find(&tag);

    if (found != _enum_values.end()) {
        return found->second;  // complete, or partly built while an enumerator's value names an earlier one
    }

    std::vector<ConstantValue> &values = _enum_values[&tag];

    for (const Enumerator &enumerator : tag.enumerators) {
        ConstantValue value = known(0, nullptr);

        if (enumerator.value != nullptr) {
            value = constant_value(enumerator.value);
            value = value.state == State::None ? without_value(State::Unevaluated) : value;
        } else if (!values.empty()) {
            value = values.back().state == State::Known ? known(values.back().value + 1, nullptr) : values.back();
        }

        values.push_back(value);
    }

    return values;
}

/**
 * The type of an enum's constants (C23 6.7.2.2): the enum's for one with a fixed underlying type, else `int` when every
 * value is known and fits it, the enum's when a known value does not; null when an unknown value leaves it open.
 */
const SemType *Checker::enum_constants_type(const TagDecl &tag) {
    const SemType *enum_type = lower_tag(&tag);
    const SemType *int_type = _types.builtin(BuiltinKind::Int);

    if (tag.enum_base != nullptr) {
        return enum_type;
    }

    const std::vector<ConstantValue> &values = enum_values(tag);
    auto fits = [&](const ConstantValue &value) {
        return value.state == State::Known && holds_integer(int_type, value.value);
    };
    auto too_big = [&](const ConstantValue &value) { return value.state == State::Known && !fits(value); };

    if (values.size() == tag.enumerators.size() && std::ranges::all_of(values, fits)) {
        return int_type;
    }

    return std::ranges::any_of(values, too_big) ? enum_type : nullptr;
}

const SemType *Checker::enumerator_type(const Enumerator &enumerator) {
    const SemType *type = constant_type(enumerator);
    const SemType *underlying = lower_tag(enumerator.owner)->tag->underlying;  // why Cove cannot tell it, if it cannot

    return type != nullptr ? type : is_unknown(underlying) ? underlying : _types.unknown();
}

/**
 * The type of the Cove enumerator `enumerator` once its enum is complete: the C compiler's answer when it was asked
 * (TagInfo::constant_types, spec 7.4), else its enum's constants' type; null while that is open.
 */
const SemType *Checker::constant_type(const Enumerator &enumerator) {
    const TagInfo &tag = *lower_tag(enumerator.owner)->tag;
    auto asked = tag.constant_types.find(enumerator.name.name);

    return asked != tag.constant_types.end() ? asked->second : enum_constants_type(*enumerator.owner);
}

/**
 * The type of the C name `path` binds as a value: an enumeration constant's the C compiler gave, when it was asked
 * (TagInfo::constant_types, spec 7.4), else the one its header gives (CName::type), as the spelling module reads it.
 */
const SemType *Checker::c_value_type(const NamePath &path) {
    const CName &c = *path.c_decl;
    const SemType *type = view_in(spelling_module(path), c.type);

    if (c.enum_type == nullptr || c.enum_type->kind != SemKind::Tag) {
        return type;
    }

    const auto &asked = c.enum_type->tag->constant_types;
    auto found = asked.find(path.segments.back().name);

    return found != asked.end() ? found->second : type;
}

/**
 * The value of `enumerator` with its type (spec 7.13): None when it comes after the enumerator whose value is being
 * built; its value's reason when it has none; Unevaluated when its enum's type is not known. While its enum is being
 * built, its type is `int` when it fits, as C23 6.7.2.2 gives it there, or its enum's fixed one.
 */
ConstantValue Checker::enumerator_value(const Enumerator &enumerator) {
    const TagDecl &tag = *enumerator.owner;
    const std::vector<ConstantValue> &values = enum_values(tag);
    auto index = static_cast<size_t>(&enumerator - tag.enumerators.data());

    if (index >= values.size()) {
        return {};
    }

    ConstantValue value = values[index];
    bool building = values.size() < tag.enumerators.size();
    const SemType *int_type = _types.builtin(BuiltinKind::Int);
    const SemType *type = building && tag.enum_base == nullptr
                              ? (value.state == State::Known && holds_integer(int_type, value.value) ? int_type : nullptr)
                              : constant_type(enumerator);

    if (value.state != State::Known) {
        return value;
    }

    return type != nullptr ? known(value.value, type) : without_value(State::Unevaluated);
}

void Checker::decide_enum_types(const EnumTypeAnswers &answers) {
    HeaderConstants constants = header_constants();
    OpenEnums open;
    FixedEnums fixed;
    std::vector<Expr *> typed;  // the expressions typed in the current round (_round_exprs)

    // The header enums first, as lower_tag below adds Cove ones to the deque.
    for (TagInfo &tag : _types.tags()) {
        if (tag.kind == TagKind::Enum && tag.def == nullptr) {
            open.emplace_back(&tag, nullptr);
        }
    }

    for (const auto &module : _program.modules) {
        _module = module.get();

        for (const TagDecl &decl : module->ast.all<TagDecl>()) {
            TagInfo *tag = decl.kind == TagKind::Enum && decl.has_body ? lower_tag(&decl)->tag : nullptr;

            if (tag != nullptr && decl.enum_base != nullptr) {
                fixed.emplace_back(&decl, module.get());
            } else if (tag != nullptr) {
                open.emplace_back(tag, module.get());
            }
        }
    }

    _round_exprs = &typed;
    ask_in_rounds(open, fixed, constants, answers);
    _round_exprs = nullptr;

    // A Cove enum still open has a value Cove gives none, so no question asks its type (spec 7.4).
    for (const auto &[tag, module] : open) {
        if (module == nullptr) {
            continue;
        }

        _module = module;
        const std::vector<ConstantValue> &values = enum_values(*tag->def);
        auto open_value = std::ranges::find_if(values, [](const ConstantValue &v) { return v.state != State::Known; });
        auto index = static_cast<size_t>(open_value - values.begin());

        if (open_value != values.end()) {
            std::string value = "the value of '" + tag->def->enumerators[index].name.name + "'";
            std::string why = open_value->state == State::Undefined        ? "C leaves " + value + " undefined"
                              : open_value->state == State::Implementation ? "the implementation chooses " + value
                                                                           : "Cove does not evaluate " + value;
            tag->underlying = _types.untold(why + ", so it cannot ask the C compiler the underlying type of '" +
                                            tag->name + "'");
        }
    }
}

/**
 * Ask the C compiler about the `open` enums in rounds, each round every one whose question is complete, as its answers
 * may complete other enums' values, until a round asks nothing; drop each enum answered from `open`. Each round first
 * lowers the `fixed` types still unknown, which a `typeof` may make depend on an answer, and forgets at its end what it
 * computed with the types still open: values, declared types and expressions' types.
 */
void Checker::ask_in_rounds(OpenEnums &open, const FixedEnums &fixed, const HeaderConstants &constants,
                            const EnumTypeAnswers &answers) {
    for (bool asked = true; asked;) {
        std::vector<EnumQuestion> questions;

        for (const auto &[decl, module] : fixed) {
            _module = module;
            TagInfo &tag = *lower_tag(decl)->tag;
            const SemType *base = !is_integer(tag.underlying) ? _types.without_quals(lower_type(decl->enum_base)) : nullptr;

            // C23 6.7.2.2 allows an integer type that is not bit-precise, and the C compiler reports any other.
            if (base != nullptr && base->kind == SemKind::Builtin && is_integer(base) && !is_bit_int(base)) {
                tag.underlying = base;
            }
        }

        for (const auto &[tag, module] : open) {
            _module = module != nullptr ? module : _module;
            std::optional<EnumQuestion> question = enum_question(*tag, constants);

            if (question.has_value()) {
                questions.push_back(std::move(*question));
            }
        }

        std::vector<EnumAnswer> given = questions.empty() ? std::vector<EnumAnswer>{} : answers(questions);

        for (size_t q = 0; q < questions.size(); q++) {
            TagInfo &tag = *questions[q].tag;
            tag.underlying = given[q].underlying;

            for (size_t j = 0; j < questions[q].constants.size(); j++) {
                tag.constant_types[questions[q].constants[j]] = given[q].constant_types[j];
            }

            std::erase_if(open, [&](const auto &entry) { return entry.first == &tag; });
        }

        for (Expr *expr : *_round_exprs) {
            expr->sem = nullptr;
            expr->auto_derefs = 0;
        }

        _round_exprs->clear();
        _enum_values.clear();
        _decl_types.clear();
        asked = !questions.empty();
    }
}

/**
 * The question that asks the C compiler `tag`'s underlying type and the types of its constants that could differ from
 * C23's (spec 7.4): a header enum's at once, a Cove enum's once every value is known; nullopt before. A Cove enum whose
 * value uses an asked header constant waits for the answer, as the constant has the open enum's type until then.
 */
std::optional<EnumQuestion> Checker::enum_question(TagInfo &tag, const HeaderConstants &header_constants) {
    EnumQuestion question{.tag = &tag, .values = {}, .constants = {}, .spelling = tag.name};
    NamedConstants constants;

    if (tag.def != nullptr) {
        const std::vector<ConstantValue> &values = enum_values(*tag.def);

        for (size_t i = 0; i < values.size(); i++) {
            if (values[i].state != State::Known) {
                return std::nullopt;
            }

            question.values.push_back(values[i].value);
            constants.emplace(tag.def->enumerators[i].name.name, values[i].value);
        }
    } else if (auto found = header_constants.find(&tag); found != header_constants.end()) {
        constants = found->second;
    }

    const SemType *int_type = _types.builtin(BuiltinKind::Int);
    auto fits = [&](const auto &constant) {
        return constant.second.has_value() && holds_integer(int_type, *constant.second);
    };

    // `enum <anonymous>`, the name TypeTable::make_tag gives a tag without one: a constant outside `int` names it, else
    // a member of it in a named record its header defines.
    if (tag.def == nullptr && tag.name.ends_with(" <anonymous>")) {
        auto outside = std::ranges::find_if(constants, [&](const auto &c) { return c.second && !fits(c); });
        question.spelling = outside != constants.end() ? "__typeof__(" + outside->first + ")" : member_spelling(tag);
    }

    // When every value fits `int`, every compiler gives each constant `int`.
    if (std::ranges::all_of(constants, fits)) {
        return question;
    }

    for (const auto &constant : constants) {
        // C23 6.7.2.2 gives such a constant the enum's type though `int` holds it, and clang before 20 `int`.
        if (fits(constant) || !constant.second.has_value()) {
            question.constants.push_back(constant.first);
        }

        // A header enum's constant has the enum's type, C23's answer: until the compiler's arrives for one asked, and
        // for one outside `int`, which libclang gives the enum's underlying type, as clang 18 does, which C cannot
        // tell from it.
        if (tag.def == nullptr) {
            tag.constant_types[constant.first] = _types.tag_type(tag);
        }
    }

    return question;
}

/**
 * C text that names the header enum without a name `tag`, through a member of its type in a record with a name its
 * header defines: `__typeof__(((struct box *)0)->kind)`; empty for none.
 */
std::string Checker::member_spelling(const TagInfo &tag) {
    for (TagInfo &record : _types.tags()) {
        bool named = record.kind != TagKind::Enum && record.def == nullptr && !record.name.ends_with(" <anonymous>");
        const std::vector<Field> *fields = named && record.c_place.file == tag.c_place.file ? fields_of(record) : nullptr;

        for (size_t i = 0; fields != nullptr && i < fields->size(); i++) {
            const Field &field = (*fields)[i];

            if (field.type->kind == SemKind::Tag && field.type->tag == &tag) {
                return "__typeof__(((" + c_declaration(_types.pointer_to(_types.tag_type(record)), "") + ")0)->" +
                       field.name + ")";
            }
        }
    }

    return "";
}

/** Each header enum's constants, from every entry of every C context, once by name (spec 7.4). */
HeaderConstants Checker::header_constants() {
    HeaderConstants constants;

    for (const auto &[file, context] : _program.c_contexts) {
        for (const std::vector<CDeclarations> *entries : {&context.names, &context.hidden}) {
            for (const CDeclarations &entry : *entries) {
                for (const auto &[name, c] : entry.values) {
                    if (c.enum_type != nullptr && c.enum_type->kind == SemKind::Tag) {
                        constants[c.enum_type->tag].emplace(name, c.constant);
                    }
                }
            }
        }
    }

    return constants;
}

} // namespace cove
