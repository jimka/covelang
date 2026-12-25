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

/**
 * The C that asks for the underlying type of the Cove enum `def` (spec 7.4): `head`, the C its values need first, then
 * its definition, each enumerator with its value in `values`, empty for one C computes as the previous plus 1.
 */
std::string enum_question(const std::string &head, const TagDecl &def, const std::vector<std::string> &values) {
    std::string attrs = attributes_text(def.attrs);
    std::string text = head + "typedef enum " + attrs + (attrs.empty() ? "{" : " {");

    for (size_t j = 0; j < values.size(); j++) {
        std::string value = values[j].empty() ? "" : " = " + values[j];
        text += (j == 0 ? " __cove_e" : ", __cove_e") + std::to_string(j) + "__" + value;
    }

    // `underlying` is a value of the enum's underlying type: a pointer to an enum is compatible only with a pointer to
    // its underlying type, one of the integer types C23 6.7.3.3 lets an enum be compatible with that are not
    // bit-precise, from `bool` to `unsigned __int128`. The answer is that type where the constants are `int`, and a
    // pointer to it where they have the enum's type.
    std::string underlying = "_Generic((__cove_enum__ *)0";

    for (auto kind = static_cast<int>(BuiltinKind::Bool); kind <= static_cast<int>(BuiltinKind::UnsignedInt128);
         kind++) {
        std::string type(builtin_spelling(static_cast<BuiltinKind>(kind), Spelling::C));
        underlying += ", " + type + " *: (" + type + ")0";
    }

    underlying += ")";

    return text + " } __cove_enum__;\nvoid __cove_value__(void) { __typeof__((_Generic(__cove_e0__, int: " +
           underlying + ", default: (__typeof__(" + underlying + ") *)0))) *__cove_result__; }\n";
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
 * `a << b` or `a >> b` in `type`, `a`'s promoted type (C23 6.5.8): Undefined for a count that is negative or not below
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
 * Whether `a * b` overflows a WideInt: whether the product of their magnitudes passes the result's limit, the maximum,
 * or for unlike signs the minimum's magnitude, one more. Not `__builtin_mul_overflow`, which on two WideInts calls
 * compiler-rt's `__muloti4` on AArch64 under clang 18, absent from libgcc, as does a check by dividing the wrapped
 * product, which the optimizer turns back into the builtin; a division of the limit needs only libgcc's `__udivti3`.
 */
bool wide_mul_overflows(WideInt a, WideInt b) {
    WideBits a_magnitude = a < 0 ? -static_cast<WideBits>(a) : static_cast<WideBits>(a);
    WideBits b_magnitude = b < 0 ? -static_cast<WideBits>(b) : static_cast<WideBits>(b);
    WideBits limit = static_cast<WideBits>(std::numeric_limits<WideInt>::max()) + ((a < 0) != (b < 0) ? 1 : 0);

    return a_magnitude != 0 && b_magnitude > limit / a_magnitude;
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

    // No `__builtin_*_overflow` on WideInts: clang-tidy 20's analyzer crashes on them. A sum overflows when its sign
    // differs from both operands', a difference when the operands' signs differ and its sign differs from a's.
    if (op == "*") {
        overflow = wide_mul_overflows(a, b);
        x *= y;
        result = static_cast<WideInt>(x);
    } else if (op == "+") {
        x += y;
        result = static_cast<WideInt>(x);
        overflow = ((a ^ result) & (b ^ result)) < 0;
    } else if (op == "-") {
        x -= y;
        result = static_cast<WideInt>(x);
        overflow = ((a ^ b) & (a ^ result)) < 0;
    } else if ((op == "/" || op == "%") && is_unsigned) {
        if (y == 0) {
            return without_value(State::Undefined);
        }

        x = op == "/" ? x / y : x % y;
    } else if (op == "/" || op == "%") {
        // A quotient a signed type does not hold, as INT_MIN / -1, is undefined, for `%` too (C23 6.5.6).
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

/** True if `expr` calls a C function or function-like macro: its callee is a name no Cove declaration or local binds. */
bool calls_c(const Expr *expr) {
    return expr->kind == ExprKind::Call && expr->lhs->kind == ExprKind::Name && expr->lhs->name.sym == nullptr &&
           expr->lhs->name.local == LocalRef{};
}

/** The names C gives a value by where they stand (C23 6.4.3.2, 6.10.10.2) or when they are compiled, clang's too. */
constexpr std::array PLACE_NAMES = {
    "__LINE__", "__FILE__", "__FILE_NAME__", "__BASE_FILE__", "__INCLUDE_LEVEL__", "__COUNTER__", "__DATE__",
    "__TIME__", "__TIMESTAMP__", "__func__", "__FUNCTION__", "__PRETTY_FUNCTION__", "__builtin_LINE",
    "__builtin_COLUMN", "__builtin_FILE", "__builtin_FILE_NAME", "__builtin_FUNCTION",
    "__builtin_is_constant_evaluated"};

/**
 * Lines that make each of PLACE_NAMES an error wherever C expands it from there on, also under a `##` or before a `#`:
 * it expands to `__has_include`, which C takes only in a directive.
 */
std::string refused_names() {
    std::string lines;

    for (const char *name : PLACE_NAMES) {
        lines += "#define " + std::string(name) + " __has_include\n";
    }

    return lines;
}

/** The C of the known `value`, cast to the integer type C computes it in. */
std::string typed_constant_text(const ConstantValue &value) {
    return "((" + c_declaration(integer_type_of(value.type), "") + ")" + c_integer_text(value.value) + ")";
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

std::optional<uint64_t> string_length(const Expr &literal) {
    constexpr std::array<uint32_t, 3> LONGER = {0x80, 0x800, 0x10000};  // the first code points of 2, 3 and 4 bytes
    std::vector<const Expr *> pieces(literal.args.begin(), literal.args.end());
    uint64_t length = 1;

    for (const Expr *piece : pieces.empty() ? std::vector<const Expr *>{&literal} : pieces) {
        std::string_view body = std::string_view(piece->text).substr(1, piece->text.size() - 2);

        for (size_t at = 0; at < body.size();) {
            bool universal = body.substr(at).starts_with("\\u") || body.substr(at).starts_with("\\U");
            std::optional<uint32_t> c = next_character(body, at, false, true);

            if (!c.has_value()) {
                return std::nullopt;
            }

            // A universal character name is its UTF-8 bytes (C23 6.4.5, RFC 3629), any other character one byte.
            auto longer = std::ranges::count_if(LONGER, [&](uint32_t first) { return *c >= first && universal; });
            length += 1 + static_cast<uint64_t>(longer);
        }
    }

    return length;
}

/**
 * The first operand of `e`, an array layer's length, that keeps it from being an integer constant expression, by C23
 * 6.6's operand rules and what each name is (spec 7.1); null for none. A literal, `sizeof`, `alignof`, an enumerator, a
 * `constexpr` object, a floating literal under a cast and a C enumeration constant are constant, and an operator is as
 * its operands; any other name C gives, or a call of one that is no C function, is as libclang reads it
 * (constant_answer), as is a cast of one that is not constant itself, as C takes a floating constant right under a cast;
 * anything else is not constant. `computed` is set where the C compiler is to judge the length (Type::computed_length):
 * for a macro's use that is not constant, but whose value it knows, as it reads a `const` object (user decision,
 * 2026-12-24), and wherever libclang cannot be asked about the use exactly as the program has it, or not for each copy.
 */
const Expr *Checker::length_operand(const Expr *e, bool &computed) {
    bool constant = e == nullptr || e->kind == ExprKind::IntLiteral || e->kind == ExprKind::CharLiteral ||
                    e->kind == ExprKind::BoolLiteral || e->kind == ExprKind::SizeofExpr ||
                    e->kind == ExprKind::SizeofType || e->kind == ExprKind::AlignofType ||
                    (e->kind == ExprKind::Cast && e->lhs->kind == ExprKind::FloatLiteral);
    bool arithmetic = e != nullptr && (e->kind == ExprKind::Paren || e->kind == ExprKind::Cast ||
                                       e->kind == ExprKind::Binary || e->kind == ExprKind::Conditional ||
                                       (e->kind == ExprKind::Unary && e->op != "&" && e->op != "*" && e->op != "++" &&
                                        e->op != "--"));

    const Expr *use = e;  // or the macro's use right under the cast `e`, where that alone is no constant

    for (const Expr *operand : constant || !arithmetic ? std::array<const Expr *, 3>{}
                                                       : std::array<const Expr *, 3>{e->cond, e->lhs, e->rhs}) {
        if (const Expr *found = operand != nullptr ? length_operand(operand, computed) : nullptr; found != nullptr) {
            use = e->kind == ExprKind::Cast ? strip_parens(operand) : e;

            if (use != found) {
                return found;
            }
        }
    }

    const Expr *callee = use != nullptr && use->kind == ExprKind::Call ? use->lhs : nullptr;
    const Expr *named = callee != nullptr ? callee : use;
    const NamePath *path = named != nullptr && named->kind == ExprKind::Name ? &named->name : nullptr;
    const Symbol *sym = path != nullptr ? path->sym : nullptr;
    const CName *c = path != nullptr && sym == nullptr ? path->c_decl : nullptr;
    const Decl *decl = sym != nullptr && sym->kind == SymbolKind::Variable ? sym->decl
                       : path != nullptr                                   ? path->local.decl
                                                                           : nullptr;
    bool by_name = callee == nullptr && path != nullptr;
    bool enumerator = by_name && ((sym != nullptr && sym->enumerator != nullptr) || path->local.enumerator != nullptr);
    bool constexpr_object = by_name && decl != nullptr && (decl->group->storage & STORAGE_CONSTEXPR) != 0;
    bool valued = by_name && c != nullptr && c->kind == CKind::Constant;

    if (constant || (arithmetic && use == e) || enumerator || constexpr_object || valued) {
        return nullptr;
    }

    // A macro or its call, a name only the C compiler knows, as `__builtin_…`, or a header's variable.
    bool given = path != nullptr && sym == nullptr && path->local == LocalRef{};

    if (!given || (callee != nullptr && c != nullptr && c->kind == CKind::Function)) {
        return use;
    }

    MacroQuestion question;
    const MacroAnswer *answer = constant_answer(e, *path, question);

    bool constant_use = answer != nullptr && answer->constant == true;
    bool fixed = answer != nullptr && answer->fixed && c != nullptr && c->kind == CKind::Macro;
    bool reads = question.told_exactly() || question.stand_in_count > 0 || !question.locals.empty();

    // Of a use that reads no object, a size the question has wrong may be why, as in a division by zero.
    if (answer != nullptr && answer->constant == false && !fixed && reads) {
        return use;
    }

    // A copy of a deferred statement may stand where a local hides a name of the expansion.
    computed = computed || !constant_use || !question.told_exactly() || _at.length_of->in_defer;

    return nullptr;
}

/**
 * Report the array `array` when it has a variable length, `[*]` or a length that is no integer constant expression
 * (length_operand), which Cove does not support, and note one the C compiler is to judge (spec 7.1).
 */
void Checker::check_array_length(Type &array) {
    Scoped length(_at.length_of, &array);
    const Expr *e = length_operand(array.array_size, array.computed_length);
    bool call = e != nullptr && e->kind == ExprKind::Call && e->close.file != nullptr;
    uint32_t from = call ? e->lhs->loc.offset : 0;
    std::string source = call ? e->loc.file->text.substr(from, e->close.offset + 1 - from) : "";
    std::string text = e != nullptr && e->kind == ExprKind::Name ? e->name.spelling() : source;

    if (array.star_loc.file != nullptr) {
        error(array.star_loc, "'[*]' declares a variable-length array, which Cove does not support: write a pointer "
                              "(spec 7.1)");
    } else if (e != nullptr) {
        error(e->loc, (text.empty() ? "this operand" : "'" + text + "'") + " keeps this array's length from being a "
                      "constant, so the array would have a variable length, which Cove does not support: give a "
                      "constant length, allocate the array, or for a parameter write a pointer, as 'int *a' (spec "
                      "7.1)");
    }
}

/**
 * The value of `expr`, the length of `array` or, with null, an index, when Cove computes it and it is not negative; else
 * nullopt.
 */
std::optional<uint64_t> Checker::constant_count(const Expr *expr, const Type *array) {
    Scoped length(_at.length_of, array);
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
        bool macro = expr->name.c_decl != nullptr && expr->name.c_decl->kind == CKind::Macro;

        return _at.length_of != nullptr && macro ? called_constant(expr) : named_constant(expr->name);
    }

    if (expr->kind == ExprKind::Cast) {
        return cast_constant(expr);
    }

    if (expr->kind == ExprKind::Unary) {
        return unary_constant(expr);
    }

    // In a copy's `static_assert`, the one size Cove knows: 0 (has_size_zero).
    if (_at.copy_args != nullptr && (expr->kind == ExprKind::SizeofType || expr->kind == ExprKind::SizeofExpr)) {
        const SemType *type = expr->kind == ExprKind::SizeofType ? lower_type(expr->type) : expr->lhs->sem;

        return has_size_zero(_types.substitute(type, *_at.copy_args))
                   ? known(0, _types.builtin(BuiltinKind::UnsignedLong))
                   : without_value(State::Unevaluated);
    }

    return expr->kind == ExprKind::Binary ? binary_constant(expr) : called_constant(expr);
}

/**
 * libclang's answer whether `use`, a use of the name `path` that C gives, a call of it or a cast of either, is an
 * integer constant expression where it is used, and its value (MacroAnswer::constant), each constant it names written as
 * one (written_constant); null when it cannot be asked, with the reason in `question`. Each probe has a block of its
 * own, as an expansion may define a tag, and the value's comes after lines that refuse the names whose value depends on
 * their place (refused_names), so an expansion that reaches one has no value, but still tells whether it is constant.
 */
const MacroAnswer *Checker::constant_answer(const Expr *use, const NamePath &path, MacroQuestion &question) {
    question.subject = "this use of '" + path.segments.back().name + "'";

    // A `constexpr` object's initializer is read in its own module's C.
    Scoped home(_at.module, spelling_module(path.loc()));
    std::string text = "(" + written_constant(use, question) + ")";
    const MacroAnswer *answer = nullptr;

    if (question.blocking == nullptr && _program.c_reader != nullptr) {
        answer = &_program.c_reader->ask(
            *_at.module, question.in_function("__cove_value__", "void",
                                           "    { __typeof__(" + text + ") *__cove_result__; }\n    { __typeof__(char[" +
                                               text + " ? 1 : 1]) *__cove_constant__; }\n    { " +
                                               computed_length_type("!~" + text) + " *__cove_fixed__; }\n" +
                                               refused_names() + "    { __auto_type __cove_integer__ = " + text +
                                               "; }\n"),
            question.tags);
    }

    return answer;
}

/**
 * The value of `use` when it is a call of a function-like macro, or of a name no header declares, that libclang gives
 * one (constant_answer); None for any other expression, and wherever the question holds what it does not write as the
 * program has it: a Cove tag, whose alignment and packing it leaves out, or what clears MacroQuestion::exact. So too in
 * an array's length for an object-like macro's name, whose value may depend on its place, and, in a deferred statement,
 * for any macro, as each copy has its own.
 */
ConstantValue Checker::called_constant(const Expr *use) {
    bool named = use->kind == ExprKind::Name;
    const CName *c = named ? use->name.c_decl : calls_c(use) ? use->lhs->name.c_decl : nullptr;

    if ((!named && (!calls_c(use) || (c != nullptr && !c->function_like))) ||
        (_at.length_of != nullptr && _at.length_of->in_defer)) {
        return {};
    }

    MacroQuestion question;
    const MacroAnswer *answer = constant_answer(use, named ? use->name : use->lhs->name, question);
    const SemType *type = answer != nullptr && answer->value != nullptr ? _types.without_quals(answer->value) : nullptr;
    bool exact = question.told_exactly() && type != nullptr && is_integer(type);

    return exact && answer->integer.has_value() ? known(*answer->integer, type) : ConstantValue{};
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

/** The `constexpr` object `path` names, when its initializer is no brace list; else null (spec 7.13). */
const Decl *Checker::constexpr_object(const NamePath &path) {
    const Decl *decl = path.sym != nullptr && path.sym->kind == SymbolKind::Variable
                           ? (path.sym->definition != nullptr ? path.sym->definition : path.sym->decl)
                           : path.local.decl;
    bool constant = decl != nullptr && decl->group != nullptr && (decl->group->storage & STORAGE_CONSTEXPR) != 0 &&
                    decl->init != nullptr && !decl->init->is_list;

    return constant ? decl : nullptr;
}

/**
 * The value of the `constexpr` object `object`, its initializer's converted to its type (spec 7.13), evaluated once; None
 * for one of no integer type, and while its own initializer is being evaluated. It is kept by whether an array's length
 * is computed and whether that array stands in a deferred statement, which decide what a macro's use gives
 * (called_constant). Two cases keep nothing: a copy's `static_assert`, where `sizeof` may be 0, and a value not known
 * while the enums outside bodies are decided, whose constants may have a type later.
 */
ConstantValue Checker::object_value(const Decl &object) {
    std::tuple asked{&object, _at.length_of != nullptr, _at.length_of != nullptr && _at.length_of->in_defer};
    auto kept = _object_values.find(asked);

    if (_at.copy_args == nullptr && kept != _object_values.end()) {
        return kept->second;
    }

    if (!_constants_in_progress.insert(&object).second) {
        return {};
    }

    // The array and the copy belong to what asks for the value, not to where the object stands.
    Place place = place_of(*object.group);
    place.length_of = _at.length_of;
    place.copy_args = _at.copy_args;
    Enter own(*this, std::move(place), object.group->in_body);
    ConstantValue value = constant_value(object.init->expr);
    _constants_in_progress.erase(&object);
    const SemType *type = _types.without_quals(decl_type(&object));

    if (!is_integer(type)) {
        value = {};
    } else if (value.state == State::Known) {
        value = fit(value.value, type, integer_type_of(type));
    }

    if (_at.copy_args == nullptr && (value.state == State::Known || !_deciding_enums)) {
        _object_values.emplace(asked, value);
    }

    return value;
}

/**
 * The value of the name `path` binds (spec 7.13): an enumerator's, a `constexpr` object's (object_value), a C name's
 * that libclang gave; None for anything else.
 */
ConstantValue Checker::named_constant(const NamePath &path) {
    const Enumerator *enumerator = path.sym != nullptr ? path.sym->enumerator : path.local.enumerator;

    if (enumerator != nullptr) {
        return enumerator_value(*enumerator);
    }

    if (const Decl *decl = constexpr_object(path)) {
        return object_value(*decl);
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

/** `+e`, `-e` or `~e` on e's promoted type, `!e` on whether e is 0 (C23 6.5.4.3); None for any other prefix. */
ConstantValue Checker::unary_constant(const Expr *expr) {
    const std::string &op = expr->op;

    if (op != "+" && op != "-" && op != "~" && op != "!") {
        return {};
    }

    // `!e` asks only whether e is 0 (C23 6.5.4.3), so it takes e's value as it is, whatever type e computes as.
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
 * `a && b` or `a || b`, on whether each value is 0, whatever type it computes as (C23 6.5.14, 6.5.15): `0 && e` and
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
 * `a op b` on the usual arithmetic type of both, or `a`'s promoted type for a shift (C23 6.5.6 to 6.5.15), `&&` and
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
    Enter own(*this, {.module = spelling_module(tag.loc)}, tag.in_body);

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
 * The type of an enum's constants (C23 6.7.3.3): the enum's for one with a fixed underlying type, else `int` when every
 * value is known and fits it, the enum's when a known value does not, libclang's answer where a value is unknown
 * (TagInfo::enum_typed_constants), null while the enum is decided or when its type cannot be told.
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

    if (std::ranges::any_of(values, too_big)) {
        return enum_type;
    }

    // A value Cove does not evaluate leaves the type to libclang's answer, once the enum is decided (decide_enum).
    const TagInfo &info = *enum_type->tag;

    return !is_integer(info.underlying) ? nullptr : info.enum_typed_constants ? enum_type : int_type;
}

const SemType *Checker::enumerator_type(const Enumerator &enumerator) {
    const SemType *type = enum_constants_type(*enumerator.owner);
    const SemType *underlying = lower_tag(enumerator.owner)->tag->underlying;  // why Cove cannot tell it, if it cannot

    return type != nullptr ? type : is_unknown(underlying) ? underlying : _types.unknown();
}

/**
 * The type of the C name `path` binds as a value, as the spelling module reads it: an enumeration constant's is C23's
 * (CName::type, spec 7.4), as the headers give any other.
 */
const SemType *Checker::c_value_type(const NamePath &path) {
    return view_in(spelling_module(path.loc()), path.c_decl->type);
}

/**
 * The value of `enumerator` with its type (spec 7.13): None when it comes after the enumerator whose value is being
 * built; its value's reason when it has none; Unevaluated when its enum's type is not known. While its enum is being
 * built, its type is `int` when it fits, as C23 6.7.3.3 gives it there, or its enum's fixed one.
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
                              : enum_constants_type(tag);

    if (value.state != State::Known) {
        return value;
    }

    return type != nullptr ? known(value.value, type) : without_value(State::Unevaluated);
}

/**
 * Why Cove cannot tell the value of `decl`'s enumerator `index`: the state of the value written on the nearest
 * enumerator at or before it, whose value an enumerator without one continues (spec 7.13).
 */
std::string Checker::unknown_value(const TagDecl &decl, size_t index) {
    while (index > 0 && decl.enumerators[index].value == nullptr) {
        index--;
    }

    std::string value = "the value of '" + decl.enumerators[index].name.name + "'";
    State state = enum_values(decl)[index].state;

    return state == State::Undefined        ? "C leaves " + value + " undefined"
           : state == State::Implementation ? "the implementation chooses " + value
                                            : "Cove does not evaluate " + value;
}

/** Keep the values of `decl`'s enumerators for cove check --index (Program::enumerator_values). */
void Checker::keep_enum_values(const TagDecl &decl) {
    const std::vector<ConstantValue> &values = enum_values(decl);

    for (size_t i = 0; i < values.size(); i++) {
        _program.enumerator_values[&decl.enumerators[i]] =
            values[i].state == State::Known ? decimal_text(values[i].value) + '\t' : "-\t" + unknown_value(decl, i);
    }
}

void Checker::decide_enum_types() {
    for (const auto &module : _program.modules) {
        for (const TagDecl &decl : module->ast.all<TagDecl>()) {
            if (decl.kind == TagKind::Enum && decl.has_body) {
                _open_enums.insert(lower_tag(&decl)->tag);
            }
        }
    }

    _types.decide_enum = [this](TagInfo &tag) { decide_enum(tag); };
    decide_enums(false);
    _deciding_enums = false;
}

void Checker::decide_enums(bool in_body) {
    for (const auto &module : _program.modules) {
        for (const TagDecl &decl : module->ast.all<TagDecl>()) {
            if (decl.kind == TagKind::Enum && decl.has_body && decl.in_body == in_body) {
                Enter own(*this, {.module = module.get()});
                lower_tag(&decl);
                keep_enum_values(decl);
            }
        }
    }
}

void Checker::decide_enum(TagInfo &tag) {
    // Erased first, so that a cycle through a `typeof`, which C rejects, finds it decided, with the silent unknown.
    if (_open_enums.erase(&tag) == 0) {
        return;
    }

    const TagDecl &decl = *tag.def;
    Enter own(*this, {.module = spelling_module(decl.loc)}, decl.in_body);

    // C23 6.7.3.3 allows a fixed type that is an integer type but not bit-precise, and clang reports any other.
    if (decl.enum_base != nullptr) {
        const SemType *base = _types.without_quals(lower_type(decl.enum_base));
        bool integer = base->kind == SemKind::Builtin && is_integer(base) && !is_bit_int(base);
        tag.underlying = integer ? base : _types.unknown();

        return;
    }

    // libclang reads the enum as C writes it (spec 7.4): each value's C, after the Cove tags and stand-ins it needs; a
    // value Cove does not write, or a type it cannot tell, leaves the type to that reason.
    MacroQuestion written;
    std::vector<std::string> values;

    for (const Enumerator &enumerator : decl.enumerators) {
        written.at = &enumerator;
        written.subject = "the value of '" + enumerator.name.name + "'";
        values.push_back(enumerator.value != nullptr ? written_constant(enumerator.value, written) : "");
    }

    if (const SemType *blocking = written.blocking) {
        std::string cannot_ask = ", so Cove cannot ask libclang the underlying type of '" + tag.name() + "'";
        tag.underlying = blocking->reason.empty() ? blocking : _types.untold(blocking->reason + cannot_ask);

        return;
    }

    std::string text = enum_question(written.head(), decl, values);
    const MacroAnswer &answer = _program.c_reader->ask(*_at.module, text, written.tags, nullptr, true);
    const SemType *type = answer.problem.empty() ? answer.value : nullptr;  // an error's recovery is no answer
    tag.enum_typed_constants = type != nullptr && type->kind == SemKind::Pointer;
    tag.underlying = tag.enum_typed_constants           ? type->base
                     : type != nullptr                  ? type
                     : answer.problem == ENUM_TOO_LARGE ? _types.too_large_enum(tag.name())
                                                        : _types.untold("libclang gives no underlying type of '" +
                                                                        tag.name() + "': " + answer.problem);
}

/**
 * The C of `expr`, a part of a constant `question` asks about, an enumerator's value (spec 7.4) or a macro's use
 * (constant_answer), each constant in it written as one: a part whose value Cove knows as that value cast to its type,
 * but in a macro's use only a Cove name, as the C of any other part tells whether it is constant to C;
 * a literal it does not evaluate, a C name and a macro argument kept as written, as written; a call of a C function or
 * function-like macro with each argument so written (written_call); an enumerator of the enum asked by its name in the
 * question, another Cove constant as its own value's C cast to its type, and any other Cove name as a stand-in of its
 * type (written_name); a type as C spells it, its Cove tags added to `question` (written_type); operators, `?:`, casts,
 * `sizeof`, `alignof` and `[]` as C, each operand so written. Of a member access, a compound literal, an operator C does
 * not have for its operands (cove_operator), `??`, `?.` and a call of a Cove function, which Cove does not write, one
 * that is no constant is a stand-in of its checked type, but in an enumerator's value, which is not checked yet; else
 * `0`, with the question blocked for that reason, as once it is blocked, since it is not asked then.
 */
std::string Checker::written_constant(const Expr *expr, MacroQuestion &question) {
    if (question.blocking != nullptr) {
        return "0";
    }

    bool cove_name = expr->kind == ExprKind::Name && (expr->name.sym != nullptr || expr->name.local != LocalRef{});
    ConstantValue value = question.at != nullptr || cove_name ? constant_value(expr) : ConstantValue{};
    auto text = [&](const Expr *part) { return written_constant(part, question); };
    auto type = [&](Type *written) { return written_type(written, question); };

    // A constant of an enum still being decided has no integer type yet, so it is written by its kind.
    if (value.state == State::Known && is_integer(integer_type_of(value.type))) {
        const Decl *object = question.at == nullptr ? constexpr_object(expr->name) : nullptr;

        return object != nullptr ? "((" + written_object_type(*object, question) + ")" + c_integer_text(value.value) + ")"
                                 : typed_constant_text(value);
    }

    if (kept_as_written(expr)) {
        return expr->macro_arg_text;  // as question_argument keeps it
    }

    std::string own;  // the reason for an operator C does not have (cove_operator)

    switch (expr->kind) {
    case ExprKind::IntLiteral:
    case ExprKind::FloatLiteral:
    case ExprKind::CharLiteral:
    case ExprKind::BoolLiteral:
    case ExprKind::NullptrLiteral:
        return expr->text;
    case ExprKind::StringLiteral:
        return literal_text(*expr);
    case ExprKind::Name:
        return written_name(expr->name, question);
    case ExprKind::Call:
        if (calls_c(expr)) {
            return written_call(expr, question);
        }

        break;
    case ExprKind::Paren:
        return "(" + text(expr->lhs) + ")";
    case ExprKind::Unary:
        return expr->op + "(" + text(expr->lhs) + ")";
    case ExprKind::PostIncDec:
        return text(expr->lhs) + expr->op;
    case ExprKind::Comma:
        return text(expr->lhs) + ", " + text(expr->rhs);
    case ExprKind::Binary:
    case ExprKind::Assign:
    case ExprKind::Conditional:
        own = cove_operator(expr);

        if (!own.empty()) {
            break;  // an impl's call, a conversion, a vector's `==` or a matrix's operator, which C does not have
        }

        return expr->kind == ExprKind::Conditional
                   ? text(expr->cond) + " ? " + text(expr->lhs) + " : " + text(expr->rhs)
                   : text(expr->lhs) + " " + expr->op + " " + text(expr->rhs);
    case ExprKind::Index: {
        if (expr->op == ":") {
            break;  // a sub-slice, a call of std's slice functions (spec 7.14)
        }

        // `s[i]` of a slice is `*s.at(i)`, an lvalue of its element (spec 7.14), which C does not subscript; both
        // operands are written all the same, for what writing them checks.
        std::string written = text(expr->lhs) + "[" + text(expr->rhs) + "]";
        std::optional<const SemType *> operand = indexed_type(expr->lhs);
        const SemType *element = slice_element(operand.value_or(nullptr));

        if (operand.has_value()) {
            return element != nullptr ? written_stand_in(element, question) : written;
        }

        break;  // an operand Cove types only when it checks the value
    }
    case ExprKind::Cast:
        return "(" + type(expr->type) + ")" + text(expr->lhs);
    case ExprKind::SizeofExpr:
        return "sizeof(" + text(expr->lhs) + ")";
    case ExprKind::SizeofType:
        return "sizeof(" + type(expr->type) + ")";
    case ExprKind::AlignofType:
        return "alignof(" + type(expr->type) + ")";
    case ExprKind::TypeArg:
        return type(expr->type);
    case ExprKind::Member:
    case ExprKind::CompoundLiteral:
    case ExprKind::MacroTokens:
    case ExprKind::Coalesce:
    case ExprKind::Chain:
        break;  // forms Cove does not write; MacroTokens is kept as written above
    }

    if (question.at == nullptr && expr->sem != nullptr && runtime_operand(expr)) {
        return written_stand_in(expr->sem, question);
    }

    std::string what = !own.empty()                              ? own
                       : expr->kind == ExprKind::Member          ? "a member access"
                       : expr->kind == ExprKind::CompoundLiteral ? "a compound literal"
                       : expr->kind == ExprKind::Call            ? "a call of a Cove function"
                       : expr->kind == ExprKind::Index && expr->op == ":" ? "a sub-slice"
                       : expr->kind == ExprKind::Index ? "an index of what Cove types only when it checks the value"
                                                                 : "'\?\?' or '?.'";
    question.block(_types.untold(question.subject + " holds " + what + ", which Cove does not write in a question"));

    return "0";
}

/**
 * The C of the name `path` in a constant `question` asks about (written_constant): an enumerator of the enum asked as
 * its name in the question, `__cove_e<k>__`; another enum's as its value's C, cast to its type; a `constexpr` object as
 * its initializer's C cast to its type; a C name as written, after the locals its expansion names, but in an
 * enumerator's value, which they block; any other Cove name as a stand-in lvalue of its type, `(*(__cove_value_<n>
 * *)0)`, which C takes only where nothing is evaluated, as in `sizeof`. An enumerator C has not declared there blocks
 * the question: one of the enum asked at or after its `at`, with that reason, and another enum's whose value is being
 * written, a cycle C rejects, with the silent unknown.
 */
std::string Checker::written_name(const NamePath &path, MacroQuestion &question) {
    const Enumerator *enumerator = path.sym != nullptr ? path.sym->enumerator : path.local.enumerator;

    // C declares an enumerator only after its value (C23 6.2.1), so `at`'s value may name only those before it.
    if (enumerator != nullptr && question.at != nullptr && enumerator->owner == question.at->owner) {
        std::string early = question.subject + " names '" + enumerator->name.name + "' before C declares it";
        question.block(enumerator >= question.at ? _types.untold(early) : nullptr);

        return "__cove_e" + std::to_string(enumerator - enumerator->owner->enumerators.data()) + "__";
    }

    // Another enum's constant: the value of the nearest one at or before it with `= e`, plus the count between them, in
    // the constant's own type, which decides that enum first (enumerator_type).
    if (enumerator != nullptr) {
        const Enumerator *valued = enumerator;

        while (valued->value == nullptr && valued != enumerator->owner->enumerators.data()) {
            valued--;
        }

        std::string type = written_type(integer_type_of(enumerator_type(*enumerator)), "", question);
        bool cycle = !_enumerators_in_progress.insert(valued).second;
        question.block(cycle ? _types.unknown() : nullptr);
        std::string base = valued->value != nullptr ? written_constant(valued->value, question) : "0";

        if (!cycle) {
            _enumerators_in_progress.erase(valued);
        }

        return "((" + type + ")((" + type + ")(" + base + ") + " + std::to_string(enumerator - valued) + "))";
    }

    // A constexpr object as its initializer's C in its type; one met again, a cycle C rejects, falls to a stand-in.
    const Decl *constant = constexpr_object(path);

    if (constant != nullptr && _constants_in_progress.insert(constant).second) {
        std::string type = written_object_type(*constant, question);
        std::string text = "((" + type + ")(" + written_constant(constant->init->expr, question) + "))";
        _constants_in_progress.erase(constant);

        return text;
    }

    if (path.sym != nullptr || path.local != LocalRef{}) {
        return written_stand_in(declared_type(path), question);  // any other Cove name
    }

    if (question.at == nullptr) {
        declare_expansion_locals(path, question);
    } else if (!path.expansion_locals.empty()) {
        question.block(_types.untold(question.subject + " holds a macro whose expansion names a local, which Cove does "
                                                        "not write in a question"));
    }

    return path.segments.back().name;
}

/**
 * A stand-in lvalue of `type` in a constant `question` asks about, `(*(__cove_value_<n> *)0)`, which C takes only where
 * nothing is evaluated, as in `sizeof` (question_argument); its typedef goes to `question`.
 */
std::string Checker::written_stand_in(const SemType *type, MacroQuestion &question) {
    std::string stand_in = "__cove_value_" + std::to_string(question.stand_in_count);
    question.add_stand_in(type, "typedef " + written_type(type, stand_in, question) + ";\n");
    question.exact = false;

    return "(*(" + stand_in + " *)0)";
}

/** The declared type of the Cove variable, function or parameter `path` names; unknown for any other name. */
const SemType *Checker::declared_type(const NamePath &path) {
    const Decl *decl = path.sym != nullptr ? (path.sym->definition != nullptr ? path.sym->definition : path.sym->decl)
                                           : path.local.decl;

    return decl != nullptr                ? decl_type(decl)
           : path.local.param != nullptr  ? param_type(*path.local.param)
           : path.local.c_name != nullptr ? path.local.c_name->type
                                          : _types.unknown();  // resolution reported it
}

/**
 * The Cove type of `expr`, the operand of `[]` in a value an enum question writes, before the value is checked (spec
 * 7.14): a Cove name's declared type and a cast's type, through parentheses, `=`, `,` and the branches of `?:`; of `+`
 * and `-`, the operand that is an array or a pointer, decayed (C23 6.5.7), and of `[]` and `*` its element, as `a[b]` is
 * `*(a + b)`, or a slice's element for its `[]`. Null for what reaches no Cove slice, which C types: a C name, a string
 * literal, a call of a C function, a number (a literal, `sizeof`, `alignof`, any other operator, a difference of
 * pointers) and a C element. nullopt for any other operand, a macro call's included, which Cove types only when it
 * checks the value.
 */
std::optional<const SemType *> Checker::indexed_type(const Expr *expr) {
    ExprKind kind = expr->kind;
    bool cove_name = kind == ExprKind::Name && (expr->name.sym != nullptr || expr->name.local != LocalRef{});
    bool sum = kind == ExprKind::Binary && (expr->op == "+" || expr->op == "-");
    bool number = kind == ExprKind::IntLiteral || kind == ExprKind::FloatLiteral || kind == ExprKind::CharLiteral ||
                  kind == ExprKind::BoolLiteral || kind == ExprKind::SizeofExpr || kind == ExprKind::SizeofType ||
                  kind == ExprKind::AlignofType || (kind == ExprKind::Binary && !sum) ||
                  (kind == ExprKind::Unary && expr->op != "*" && expr->op != "&" && expr->op != "++" && expr->op != "--");

    const CName *callee = calls_c(expr) ? expr->lhs->name.c_decl : nullptr;  // a macro's result may be Cove's

    if ((kind == ExprKind::Name && !cove_name) || kind == ExprKind::StringLiteral || number ||
        (callee != nullptr && callee->kind == CKind::Function)) {
        return nullptr;
    }

    if (cove_name || kind == ExprKind::Cast) {
        return cove_name ? declared_type(expr->name) : lower_type(expr->type);
    }

    if (kind == ExprKind::Paren || kind == ExprKind::Assign || kind == ExprKind::Comma) {
        return indexed_type(kind == ExprKind::Comma ? expr->rhs : expr->lhs);
    }

    // A `?:` has its branches' type, which a branch that reaches no slice, as a null pointer constant, does not decide.
    if (kind == ExprKind::Conditional) {
        std::optional<const SemType *> lhs = indexed_type(expr->lhs);
        std::optional<const SemType *> rhs = indexed_type(expr->rhs);

        return !lhs.has_value() || !rhs.has_value() ? std::nullopt : *lhs != nullptr ? lhs : rhs;
    }

    bool index = kind == ExprKind::Index && expr->op != ":";
    bool deref = kind == ExprKind::Unary && expr->op == "*";

    if (!index && !deref && !sum) {
        return std::nullopt;
    }

    // `*p` is `p[0]`. The operand that points: `p + n`, `n + p`, `p - n`, `p[n]` and `n[p]`; `p - q` is a number.
    std::optional<const SemType *> lhs = indexed_type(expr->lhs);
    std::optional<const SemType *> rhs = deref ? std::optional<const SemType *>(nullptr) : indexed_type(expr->rhs);
    auto points = [](std::optional<const SemType *> type) {
        return type.has_value() && *type != nullptr &&
               ((*type)->kind == SemKind::Array || (*type)->kind == SemKind::Pointer);
    };
    bool minus = sum && expr->op == "-";
    std::optional<const SemType *> pointer = points(lhs) && (!minus || (rhs.has_value() && !points(rhs))) ? lhs
                                             : !minus && points(rhs)                                        ? rhs
                                                                                                            : std::nullopt;
    const SemType *element = index ? slice_element(lhs.value_or(nullptr)) : nullptr;

    if (element != nullptr || pointer.has_value()) {
        return element != nullptr ? element : sum ? _types.decayed(*pointer) : (*pointer)->base;
    }

    return lhs.has_value() && rhs.has_value() ? std::optional<const SemType *>(nullptr) : std::nullopt;
}

/**
 * Cove's reason for not writing `expr`, an operator in a value an enum question writes, as C, which does not have it for
 * its operands' types: an operator trait's with a struct operand, which calls an impl's function (spec 8.8), `==`
 * and `!=` on vectors, which give one `bool` (7.11), a binary operator on a matrix, a product or column by column
 * (7.17), and a `?:` with a slice or `Str` branch beside another type or an `=` to one from another, which convert
 * (7.14, 7.7). Empty for any other operator, and where an operand is of a form Cove types only when it checks the
 * value. An operand has its indexed_type, a C name or C function's call its C type.
 */
std::string Checker::cove_operator(const Expr *expr) {
    auto type_of = [&](const Expr *operand) -> std::optional<const SemType *> {
        const Expr *bare = strip_parens(operand);
        const Expr *named = calls_c(bare) ? bare->lhs : bare;
        bool c_name = named->kind == ExprKind::Name && named->name.c_decl != nullptr && named->name.sym == nullptr &&
                      named->name.local == LocalRef{};
        const SemType *type = c_name ? c_value_type(named->name) : nullptr;
        std::optional<const SemType *> typed = !c_name                          ? indexed_type(operand)
                                               : named == bare                   ? std::optional(type)
                                               : type->kind == SemKind::Function ? std::optional(type->base)
                                                                                 : std::nullopt;

        return typed.has_value() && *typed != nullptr ? _types.without_quals(*typed) : typed;
    };
    std::optional<const SemType *> lhs = type_of(expr->lhs);
    std::optional<const SemType *> rhs = type_of(expr->rhs);
    const SemType *left = lhs.value_or(nullptr);
    const SemType *right = rhs.value_or(nullptr);
    auto converts = [](const SemType *type) { return slice_element(type) != nullptr || is_std_str(type); };
    bool other = lhs.has_value() && rhs.has_value() && left != right;  // types are interned
    bool record = operator_struct(left, right) != nullptr;
    bool vector = (left != nullptr && left->kind == SemKind::Vector) ||
                  (right != nullptr && right->kind == SemKind::Vector);
    bool matrix = (left != nullptr && left->kind == SemKind::Matrix) ||
                  (right != nullptr && right->kind == SemKind::Matrix);
    const std::string &op = expr->op;

    if (expr->kind == ExprKind::Conditional) {
        return other && (converts(left) || converts(right)) ? "a '?:' that converts to a slice or 'Str'" : "";
    }

    if (expr->kind == ExprKind::Assign) {
        return op == "=" && other && converts(left) ? "an assignment that converts to a slice or 'Str'" : "";
    }

    return find_operator(op) != nullptr && record ? "an operator trait's '" + op + "'"
           : (op == "==" || op == "!=") && vector ? "'" + op + "' on vectors"
           : matrix                               ? "'" + op + "' on a matrix"
                                                  : "";
}

/**
 * The C of `call`, a call of a C function or function-like macro, with each argument as written_constant writes it,
 * after the locals its expansion names, which an enumerator's value leaves to C.
 */
std::string Checker::written_call(const Expr *call, MacroQuestion &question) {
    std::string text = call->lhs->name.segments.back().name + "(";
    question.exact &= !call->lhs->name.stringizes;  // a `#` reads the program's own text of an argument

    if (question.at == nullptr) {
        declare_expansion_locals(call->lhs->name, question);
    }

    // By index, so that an empty first argument keeps its comma.
    for (size_t i = 0; i < call->args.size(); i++) {
        text += (i == 0 ? "" : ", ") + written_constant(call->args[i], question);
    }

    return text + ")";
}

/**
 * The C declaration of `name` of `type`, or `type` as C spells it with an empty `name`, in a constant `question` asks
 * about, with its Cove tags added (add_value_tags); a placeholder, with the question blocked, for a type Cove cannot
 * tell or one a type parameter decides, as a blocked question is not asked.
 */
std::string Checker::written_type(const SemType *type, const std::string &name, MacroQuestion &question) {
    const SemType *param = type_param_in(type);
    const SemType *untold = is_unknown(type)   ? type
                            : param != nullptr ? _types.untold(question.subject + " depends on '" +
                                                               param->param->name.name + "'")
                                               : nullptr;

    if (type == nullptr || untold != nullptr) {
        question.block(untold != nullptr ? untold : _types.unknown());

        return "int " + name;  // a placeholder: a blocked question is not asked
    }

    add_value_tags(type, question);

    return c_declaration(type, name);
}

/**
 * The C of the type `type`, as a constant `question` asks about (written_type): a C typedef of the module asked, and
 * pointers to one, by its name, as its type alone lacks the alignment its attributes give; a built-in type, a tag and
 * pointers to them as C spells them. Any other form, as a qualified one, is written by its type, which leaves the question
 * inexact.
 */
std::string Checker::written_type(Type *type, MacroQuestion &question) {
    const Type *base = type;
    std::string stars;
    auto plain = [](const Type &part) { return part.attrs.empty() && part.quals == 0 && part.lanes.name.empty(); };

    for (; base->kind == TypeKind::Pointer && plain(*base); base = base->base) {
        stars += "*";
    }

    const NamePath &path = base->name;

    if (plain(*base) && base->kind == TypeKind::Named && path.c_decl != nullptr && path.sym == nullptr &&
        path.local == LocalRef{} && spelling_module(path.loc()) == _at.module) {
        return path.segments.back().name + " " + stars;
    }

    question.exact &= plain(*base) && (base->kind == TypeKind::Builtin || base->kind == TypeKind::Tag);

    return written_type(lower_type(type), "", question);
}

/**
 * The C of the type of the `constexpr` object `object`, whose value a constant `question` writes in its place
 * (written_type); the question is inexact for one that `auto` types or that has attributes, as an alignment.
 */
std::string Checker::written_object_type(const Decl &object, MacroQuestion &question) {
    const DeclGroup &group = *object.group;
    bool plain = object.attrs.empty() && group.attrs.empty() && group.align_type == nullptr &&
                 group.align_expr == nullptr && object.type->kind != TypeKind::Inferred;
    question.exact &= plain;

    return plain ? written_type(object.type, question)
                 : written_type(_types.without_quals(decl_type(&object)), "", question);
}

} // namespace cove
