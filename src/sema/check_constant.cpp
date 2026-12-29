// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The values of integer constant expressions (C23 6.6), where the checker can know them exactly (spec 7.13): literals,
// enumerators, `constexpr` objects, C names with a value, and arithmetic over those; libclang tells the value of an
// enumerator whose expression is another. They judge the arguments of `[[exact]]` parameters, index designators (spec
// 5.5) and vector lanes (spec 7.11), and what keeps an array length from being one (spec 7.1).

#include <bit>
#include <cctype>
#include <charconv>
#include <limits>
#include <string_view>

#include "sema/check_internal.h"
#include "sema/lookup.h"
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

/** A value that needs as many bits, by which C chooses an enum's type, as those from `low` to `high`: 8, 16, 32, … */
WideInt value_of_width(WideInt low, WideInt high) {
    uint32_t width = 8;  // the bits of `char`, the narrowest type an enum may have

    while (width < WIDE_BITS && std::max(high, -1 - low) >> (low < 0 ? width - 1 : width) != 0) {
        width *= 2;
    }

    return low < 0 ? -(WideInt{1} << (width / 2 - 1)) - 1 : WideInt{1} << (width / 2);
}

/** The question for the underlying type of an enum with `def`'s attributes and one enumerator, `value`. */
CQuestion enum_question(const TagDecl &def, WideInt value) {
    std::string attrs = attributes_text(def.attrs);

    // `underlying` is a value of the enum's underlying type: a pointer to an enum is compatible only with a pointer to
    // its underlying type, one of the integer types C23 6.7.3.3 lets an enum be compatible with that are not
    // bit-precise, from `bool` to `unsigned __int128`.
    std::string underlying = "_Generic((__cove_enum__ *)0";

    for (auto kind = static_cast<int>(BuiltinKind::Bool); kind <= static_cast<int>(BuiltinKind::UnsignedInt128);
         kind++) {
        std::string type(builtin_spelling(static_cast<BuiltinKind>(kind), Spelling::C));
        underlying += ", " + type + " *: (" + type + ")0";
    }

    CQuestion question = probe_question(CQuestion::Kind::Value, result_probe(underlying + ")"), "void",
                                        "typedef enum " + attrs + (attrs.empty() ? "{" : " {") + " __cove_e__ = " +
                                            c_integer_text(value) + " } __cove_enum__;\n");
    question.warnings = CWarnings::Some;

    return question;
}

/** The unknown underlying type of the enum `name`, for libclang's `problem` with its question. */
const SemType *untold_underlying(TypeTable &types, const std::string &name, const std::string &problem) {
    return problem == ENUM_TOO_LARGE ? types.too_large_enum(name)
                                     : types.untold("libclang gives no underlying type of '" + name + "': " + problem);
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
ConstantValue shift(std::string_view op, WideInt a, WideInt b, const SemType *type) {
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
ConstantValue arithmetic(std::string_view op, WideInt a, WideInt b, const SemType *type) {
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
std::optional<bool> comparison(std::string_view op, WideInt a, WideInt b, bool is_unsigned) {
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
std::optional<std::string_view> character_body(std::string_view text) {
    size_t open = text.find('\'');

    if (open == std::string::npos || text.size() < open + 3 || text.back() != '\'') {
        return std::nullopt;
    }

    return std::string_view(text).substr(open + 1, text.size() - open - 2);
}

} // namespace

std::string own_form(const Expr *expr) {
    ExprKind kind = expr->kind;
    bool call = kind == ExprKind::Call && expr->called->callee.kind != Callee::Kind::C && !is_expansion_call(*expr);
    SemKind left = expr->lhs != nullptr && expr->lhs->sem != nullptr ? expr->lhs->sem->kind : SemKind::Unknown;
    SemKind right = expr->rhs != nullptr && expr->rhs->sem != nullptr ? expr->rhs->sem->kind : SemKind::Unknown;
    bool own = expr->called->callee.has_receiver() || expr->rare->converted_from != nullptr ||
               expr->rare->str_literal != nullptr ||
               ((left == SemKind::Vector || right == SemKind::Vector) && (expr->op == "==" || expr->op == "!=")) ||
               ((left == SemKind::Matrix || right == SemKind::Matrix) && kind != ExprKind::SizeofExpr) || expr->swizzle;

    return kind == ExprKind::Coalesce || kind == ExprKind::Chain ? "'?\?' or '?.'"
           : kind == ExprKind::Index && expr->op == ":"          ? "a sub-slice"
           : call                                                ? "a call of a Cove function"
           : own                                                 ? "an operator of Cove's own"
                                                                 : "";
}

namespace {

/** The names C gives a value by where they stand (C23 6.4.3.2, 6.10.10.2) or when they are compiled, clang's too. */
constexpr std::array PLACE_NAMES = {
    "__LINE__", "__FILE__", "__FILE_NAME__", "__BASE_FILE__", "__INCLUDE_LEVEL__", "__COUNTER__", "__DATE__",
    "__TIME__", "__TIMESTAMP__", "__func__", "__FUNCTION__", "__PRETTY_FUNCTION__", "__builtin_LINE",
    "__builtin_COLUMN", "__builtin_FILE", "__builtin_FILE_NAME", "__builtin_FUNCTION",
    "__builtin_is_constant_evaluated"};

/** Three of them that have one length everywhere, for a string, of which nothing else is read (C23 6.10.10.2). */
constexpr const char *DATES = "#define __DATE__ \"Mmm dd yyyy\"\n#define __TIME__ \"hh:mm:ss\"\n"
                              "#define __TIMESTAMP__ \"Ddd Mmm dd hh:mm:ss yyyy\"\n";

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

} // namespace

std::optional<unsigned char> single_character(std::string_view text) {
    std::optional<std::string_view> body = text.starts_with('\'') ? character_body(text) : std::nullopt;
    size_t at = 0;
    auto character = body.has_value() ? next_character(*body, at, false, false) : std::nullopt;

    return character.has_value() && at == body->size() && *character <= UINT8_MAX
               ? std::optional(static_cast<unsigned char>(*character))
               : std::nullopt;
}

std::optional<uint32_t> prefixed_character(std::string_view text) {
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

    const Expr *callee = use != nullptr && use->kind == ExprKind::Call ? strip_parens(use->lhs) : nullptr;
    const Expr *named = callee != nullptr ? callee : use;
    const NamePath *path = named != nullptr && named->kind == ExprKind::Name ? &named->name : nullptr;
    const Symbol *sym = path != nullptr ? path->to.sym() : nullptr;
    const CName *c = path != nullptr ? path->to.c_name() : nullptr;
    const Decl *decl = sym != nullptr && sym->kind == SymbolKind::Variable ? sym->decl
                       : path != nullptr                                   ? path->to.decl()
                                                                           : nullptr;
    bool by_name = callee == nullptr && path != nullptr;
    bool enumerator = by_name && ((sym != nullptr && sym->enumerator != nullptr) || path->to.enumerator() != nullptr);
    bool constexpr_object = by_name && decl != nullptr && (decl->group->storage & STORAGE_CONSTEXPR) != 0;
    bool valued = by_name && c != nullptr && c->kind == CKind::Constant;

    if (constant || (arithmetic && use == e) || enumerator || constexpr_object || valued) {
        return nullptr;
    }

    // A macro or its call, a name only the C compiler knows, as `__builtin_…`, or a header's variable.
    bool given = path != nullptr && sym == nullptr && !path->to.is_local();

    if (!given || (callee != nullptr && c != nullptr && c->kind == CKind::Function)) {
        return use;
    }

    MacroQuestion question;
    const MacroAnswer *answer = constant_answer(e, *path, question);

    bool constant_use = answer != nullptr && answer->constant == true;
    bool macro = c != nullptr && c->kind == CKind::Macro;
    bool fixed = answer != nullptr && answer->fixed && macro;
    bool told = answer != nullptr && question.told_exactly(*answer);
    bool reads = told || question.stand_in_count > 0;

    // A question declares each Cove name that the generated C does, so a name still undeclared is one C lacks.
    std::string name = macro && told ? undeclared_name(answer->problem) : "";

    if (!name.empty() && name.find("__") == std::string::npos && !holds_undeclared(e, name)) {
        bool unexpanded = c_meaning(*_at.module, name).macro.name != nullptr;
        error(use->loc, "'" + path->segments.back().name + "' names '" + name + "', which " +
                            (unexpanded ? "is only a function-like macro here, and C leaves it a name, which nothing "
                                          "declares (spec 2.4)"
                                        : "the generated C does not declare: a macro reads C names, not Cove's "
                                          "(spec 2.4)"));

        return nullptr;
    }

    // Of a use that reads no object, a size the question has wrong may be why, as in a division by zero.
    if (answer != nullptr && answer->constant == false && !fixed && reads) {
        return use;
    }

    computed = computed || !constant_use || !told;

    return nullptr;
}

/**
 * Report the array `array` when it has a variable length, `[*]` or a length that is no integer constant expression
 * (length_operand), which Cove does not support, and note one the C compiler is to judge (spec 7.1).
 */
void Checker::check_array_length(Type &array) {
    Scoped length(_at.in_length, true);
    const Expr *e = length_operand(array.array_size, array.computed_length);

    // A view the checker made, as of the `s` of `s == "x"`, is quoted as the operand it is made of (make_view).
    while (e != nullptr && e->made) {
        e = e->lhs;
    }

    if (array.rare->star_loc.file != nullptr) {
        error(array.rare->star_loc, "'[*]' declares a variable-length array, which Cove does not support: write a "
                                    "pointer (spec 7.1)");
    } else if (e != nullptr) {
        error(e->loc, "'" + e->loc.file->text.substr(e->begin, e->end - e->begin) + "' keeps this array's length from "
                      "being a constant, so the array would have a variable length, which Cove does not support: give "
                      "a constant length, allocate the array, or for a parameter write a pointer, as 'int *a' (spec "
                      "7.1)");
    }
}

/**
 * The value of `expr`, the length of `array` or, with null, an index, when Cove computes it and it is not negative; else
 * nullopt, a negative length reported.
 */
std::optional<uint64_t> Checker::constant_count(const Expr *expr, const Type *array) {
    Scoped length(_at.in_length, _at.in_length || array != nullptr);
    ConstantValue value = constant_value(expr);
    bool known = value.state == ConstantValue::State::Known && value.value >= 0 && value.value <= UINT64_MAX;

    if (array != nullptr && value.state == ConstantValue::State::Known && value.value < 0) {
        error(expr->loc, "an array's length cannot be " + decimal_text(value.value) + ", a negative number (C23 6.7.7.3)");
    }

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
        bool macro = expr->name.to.c_name() != nullptr && expr->name.to.c_name()->kind == CKind::Macro;

        return _at.in_length && macro ? called_constant(expr) : named_constant(expr->name);
    }

    if (expr->kind == ExprKind::Cast || expr->kind == ExprKind::Unary || expr->kind == ExprKind::Binary) {
        ConstantValue value = expr->kind == ExprKind::Cast    ? cast_constant(expr)
                              : expr->kind == ExprKind::Unary ? unary_constant(expr)
                                                              : binary_constant(expr);
        const Expr *macro = taken_apart(expr);  // after its operands' values, for which each macro call is checked

        while (macro != nullptr && macro->lhs != nullptr) {
            macro = strip_parens(macro->lhs);  // to the name of what is called, also of `ALONE(AT)(p)`
        }

        return macro == nullptr ? value : asked_constant(expr, macro->name);
    }

    // In a copy's `static_assert`, the one size Cove knows: 0 (has_size_zero).
    if (_at.copy_args != nullptr && (expr->kind == ExprKind::SizeofType || expr->kind == ExprKind::SizeofExpr)) {
        const SemType *type = expr->kind == ExprKind::SizeofType ? lower_type(expr->type) : expr->lhs->sem;

        return has_size_zero(_types.substitute(type, *_at.copy_args))
                   ? known(0, _types.builtin(BuiltinKind::UnsignedLong))
                   : without_value(State::Unevaluated);
    }

    return called_constant(expr);
}

/**
 * libclang's answer whether `use`, a use of the name `path` that C gives, a call of it or a cast of either, is an
 * integer constant expression where it is used, and its value (MacroAnswer::constant), each constant it names written as
 * one (written_constant); null when it cannot be asked, with the reason in `question`. Each probe has a block of its
 * own, as an expansion may define a tag, and the value's comes after lines that refuse the names whose value depends on
 * their place (refused_names), with the locals again, so a use that reaches one has no value, but still tells its kind.
 */
const MacroAnswer *Checker::constant_answer(const Expr *use, const NamePath &path, MacroQuestion &question) {
    question.subject = "this use of '" + path.segments.back().name + "'";
    check_expr(const_cast<Expr *>(use));  // as writing it reads what the checker finds
    // A `constexpr` object's initializer is read in its own module's C.
    Scoped home(_at.module, spelling_module(path.loc()));
    std::string text = "(" + written_constant(use, question) + ")";
    const MacroAnswer *answer = nullptr;

    if (question.blocking == nullptr) {
        answer = &_program.c_reader->ask(
            *_at.module, question.in_function(CQuestion::Kind::Value,
                                           "    " + result_probe(text) + "\n    { __typeof__(char[" + text +
                                               " ? 1 : 1]) *__cove_constant__; }\n    { " +
                                               computed_length_type("!~" + text) + " *__cove_fixed__; }\n" +
                                               refused_names() + "    {\n" + question.locals +
                                               "    __auto_type __cove_integer__ = " + text + "; }\n"));
    }

    return answer;
}

/**
 * The value of `use` when it is a call of a function-like macro, or of a name no header declares, that libclang gives
 * one (constant_answer); None for any other expression, and wherever the question holds what it does not write as the
 * program has it (MacroQuestion::told_exactly). So too in an array's length for an object-like macro's name, whose
 * value may depend on its place.
 */
ConstantValue Checker::called_constant(const Expr *use) {
    bool named = use->kind == ExprKind::Name;

    if (use->kind == ExprKind::Call) {
        check_expr(const_cast<Expr *>(use));  // which finds what it calls
    }

    const Callee &called = use->called->callee;
    const CName *c = named ? use->name.to.c_name() : called.c_name;

    if (!named && (called.kind != Callee::Kind::C || (c != nullptr && !c->function_like))) {
        return {};
    }

    return asked_constant(use, named ? use->name : strip_parens(use->lhs)->name);
}

/** The value libclang gives `use`, which uses the macro `path` names, as constant_answer asks; None for none. */
ConstantValue Checker::asked_constant(const Expr *use, const NamePath &path) {
    MacroQuestion question;
    const MacroAnswer *answer = constant_answer(use, path, question);
    const SemType *type = answer != nullptr && answer->value != nullptr ? _types.without_quals(answer->value) : nullptr;
    bool exact = type != nullptr && is_integer(type) && question.told_exactly(*answer);

    return exact && answer->integer.has_value() ? known(*answer->integer, type) : ConstantValue{};
}

/**
 * The value of a prefixed character constant `text` (C23 6.4.4.5), of the type libclang gives it: the code point of its
 * one character, the only one the lexer takes (spec 7.1), when the type holds it.
 */
ConstantValue Checker::prefixed_constant(std::string_view text) {
    std::optional<uint32_t> character = prefixed_character(text);
    const SemType *type = _types.without_quals(prefixed_character_type(text));

    if (!character.has_value()) {
        return ConstantValue{};
    }

    return is_integer(type) && holds_integer(type, *character) ? known(*character, type) : ConstantValue{};
}

/** The `constexpr` object `path` names, else null (spec 7.13). */
const Decl *Checker::constexpr_object(const NamePath &path) {
    const Symbol *sym = path.to.sym();
    const Decl *decl = sym != nullptr && sym->kind == SymbolKind::Variable ? sym->decl : path.to.decl();
    bool constant = decl != nullptr && decl->group != nullptr && (decl->group->storage & STORAGE_CONSTEXPR) != 0 &&
                    decl->init != nullptr;

    return constant ? decl : nullptr;
}

/**
 * The value of the `constexpr` object `object`, its initializer's converted to its type (spec 7.13), evaluated once; None
 * for one of no integer type, and while its own initializer is being evaluated. It is kept by whether an array's length
 * is computed, which decides what a macro's use gives (called_constant). A copy's `static_assert`, where `sizeof` may be
 * 0, keeps its own.
 */
ConstantValue Checker::object_value(const Decl &object) {
    std::pair asked{&object, _at.in_length};
    auto &values = _at.copy_args != nullptr ? _copy_object_values : _object_values;

    if (auto kept = values.find(asked); kept != values.end()) {
        return kept->second;
    }

    if (!_constants_in_progress.insert(&object).second) {
        return {};
    }

    // The array and the copy belong to what asks for the value, not to where the object stands.
    Place place = place_of(*object.group);
    place.in_length = _at.in_length;
    place.copy_args = _at.copy_args;
    place.in_initializer = true;
    Enter own(*this, std::move(place), object.group->in_body);
    ConstantValue value = constant_value(object.init->expr);
    check_initializer(value.state == State::Known ? nullptr : object.init, decl_type(&object));  // for a question
    _constants_in_progress.erase(&object);
    const SemType *type = _types.without_quals(decl_type(&object));

    if (!is_integer(type)) {
        value = {};
    } else if (value.state == State::Known) {
        value = fit(value.value, type, integer_type_of(type));
    }

    values.emplace(asked, value);

    return value;
}

/**
 * The value of the name `path` binds (spec 7.13): an enumerator's, a `constexpr` object's (object_value), a C name's
 * that libclang gave; None for anything else.
 */
ConstantValue Checker::named_constant(const NamePath &path) {
    const Enumerator *enumerator = path.to.sym() != nullptr ? path.to.sym()->enumerator : path.to.enumerator();

    if (enumerator != nullptr) {
        return enumerator_value(*enumerator);
    }

    if (const Decl *decl = constexpr_object(path)) {
        return object_value(*decl);
    }

    // A macro whose expansion names a local is typed with it where it is used (expansion_type), as its value is.
    const CName *c = path.rare->expansion_locals.empty() ? path.to.c_name() : nullptr;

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
    std::string_view op = expr->op;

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
    std::string_view op = expr->op;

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
 * The values of `tag`'s enumerators in order, built once: one with `= e` takes `e`'s (written_value), which may name an
 * enumerator before it, and any other continues the previous one (next_value).
 */
const std::vector<EnumeratorValue> &Checker::enum_values(const TagDecl &tag) {
    lower_tag(&tag);  // decides the enum first, which builds the values of one without a fixed type
    auto found = _enum_values.find(&tag);

    if (found != _enum_values.end()) {
        return found->second;  // complete, or partly built while an enumerator's value names an earlier one
    }

    std::vector<EnumeratorValue> &values = _enum_values[&tag];
    Enter own(*this, {.module = spelling_module(tag.loc)}, tag.in_body);

    for (const Enumerator &enumerator : tag.enumerators) {
        values.push_back(enumerator.value != nullptr ? written_value(enumerator) : next_value(tag, values));
    }

    return values;
}

/** `enumerator`'s value; null, and noted, where C has not declared it, as its enum's values are being built. */
const EnumeratorValue *Checker::built_value(const Enumerator &enumerator) {
    const std::vector<EnumeratorValue> &values = enum_values(*enumerator.owner);
    auto index = static_cast<size_t>(&enumerator - enumerator.owner->enumerators.data());
    _named_early = index < values.size() ? _named_early : " names '" + enumerator.name.name + "' before C declares it";

    return index < values.size() ? &values[index] : nullptr;
}

/**
 * The value of an enumerator of `tag` without `= e` after `values` (C23 6.7.3.3): 0, or the previous plus 1, of its type
 * or, where that does not hold it, `long` or `unsigned long`, which wraps, but for a fixed type, where check_tag errs.
 */
EnumeratorValue Checker::next_value(const TagDecl &tag, const std::vector<EnumeratorValue> &values) {
    EnumeratorValue before_first{.value = known(-1, nullptr), .in_c = -1, .type = _types.builtin(BuiltinKind::Int)};
    EnumeratorValue next = values.empty() ? before_first : values.back();

    if (next.in_c.has_value() && !holds_integer(integer_type_of(next.type), ++*next.in_c)) {
        bool is_unsigned = is_unsigned_builtin(integer_type_of(next.type)->builtin);
        next.type = _types.builtin(is_unsigned ? BuiltinKind::UnsignedLong : BuiltinKind::Long);
        *next.in_c -= tag.enum_base != nullptr || holds_integer(next.type, *next.in_c) ? 0 : WideInt{1} << 64;  // wraps
    }

    next.value.value = next.in_c.value_or(0);

    return next;
}

/**
 * The value of `enumerator`'s `= e`: Cove's, where it evaluates `e` (constant_value), else, with `e` checked, the one
 * libclang gives when asked for it alone, which is also the enumerator's for every reader where it is `exact`: the
 * probe `__cove_fixed__` is a `constexpr` object, so clang takes no value there that overflows or that it folds as an
 * extension. Its type is `int` where that holds it, else `e`'s (C23 6.7.3.3).
 */
EnumeratorValue Checker::written_value(const Enumerator &enumerator) {
    const SemType *int_type = _types.builtin(BuiltinKind::Int);

    // No target converts its `?:`s, so they get their types here, though an enum in a body has no place of its own.
    Scoped waiting(_at.waiting_conditionals, {});
    Scoped early(_named_early, {});
    ConstantValue value = constant_value(enumerator.value);

    if (value.state == State::Known) {
        const SemType *type = holds_integer(int_type, value.value) ? int_type : value.type;

        return {.value = value, .in_c = value.value, .type = type};
    }

    EnumeratorValue made{.value = value.state == State::None ? without_value(State::Unevaluated) : value};
    check_expr(enumerator.value);
    settle_conditionals();

    MacroQuestion question;
    question.subject = "the value of '" + enumerator.name.name + "'";
    question.block(_named_early.empty() ? nullptr : _types.untold(question.subject + _named_early));
    std::string text = written_constant(enumerator.value, question);
    std::string name = lower_tag(enumerator.owner)->tag->name();

    // One line for the first probes, so that an error in the value drops them (UnitReader::read_answer).
    std::string body = "    { enum { __cove_e__ = " + text + " }; __typeof__(char[__cove_e__ ? 1 : 1]) " +
                       "*__cove_constant__; __auto_type __cove_integer__ = +__cove_e__; }\n    " +
                       result_probe(text) + "\n" + refused_names() + "    {\n" + question.locals +
                       "    constexpr __auto_type __cove_fixed__ = " + text + "; }\n";
    CQuestion asked = question.in_function(CQuestion::Kind::Value, body);
    asked.warnings = CWarnings::Some;
    const MacroAnswer &answer = _program.c_reader->ask(*_at.module, asked);
    made.in_c = question.blocking == nullptr && answer.constant == true ? answer.integer : std::nullopt;
    std::string unwritten = question.subject + question.unwritten + ", which Cove does not write in a question";
    question.block(made.in_c.has_value() || question.unwritten.empty() ? nullptr : _types.untold(unwritten));
    std::string cannot_ask = ", so Cove cannot ask libclang the underlying type of '" + name + "'";
    made.type = holds_integer(int_type, made.in_c.value_or(0)) ? int_type : _types.without_quals(answer.value);
    made.type = made.in_c.has_value()               ? made.type
                : question.blocking == nullptr      ? untold_underlying(_types, name, answer.problem)
                : question.blocking->reason.empty() ? question.blocking
                                                    : _types.untold(question.blocking->reason + cannot_ask);
    made.exact = question.told_exactly(answer) && answer.fixed && made.value.state == State::Unevaluated;

    // Where Cove gives no answer of its own, libclang's is the value, if it is the program's wherever it stands.
    if (made.exact && made.in_c.has_value()) {
        made.value = known(*made.in_c, made.type);
    }

    return made;
}

/** The type `enumerator` has where it is named (EnumeratorValue::type), the enum's for one with a fixed type. */
const SemType *Checker::enumerator_type(const Enumerator &enumerator) {
    const EnumeratorValue *built = built_value(enumerator);

    const SemType *type = built != nullptr ? built->type : _types.unknown();

    return enumerator.owner->enum_base != nullptr ? lower_tag(enumerator.owner) : type;
}

/**
 * The type of the C name `path` binds as a value, as the spelling module reads it: an enumeration constant's is C23's
 * (CName::type, spec 7.4), as the headers give any other.
 */
const SemType *Checker::c_value_type(const NamePath &path) {
    return view_in(spelling_module(path.loc()), path.to.c_name()->type);
}

/**
 * The value of `enumerator` with its type (spec 7.13): None when it comes after the enumerator whose value is being
 * built; its value's reason when it has none; Unevaluated when its type is not known.
 */
ConstantValue Checker::enumerator_value(const Enumerator &enumerator) {
    const EnumeratorValue *built = built_value(enumerator);
    ConstantValue value = built != nullptr ? built->value : ConstantValue{};
    const SemType *type = enumerator_type(enumerator);

    if (value.state != State::Known) {
        return value;
    }

    return !is_unknown(type) ? known(value.value, type) : without_value(State::Unevaluated);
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
    State state = enum_values(decl)[index].value.state;

    return state == State::Undefined        ? "C leaves " + value + " undefined"
           : state == State::Implementation ? "the implementation chooses " + value
                                            : "Cove does not evaluate " + value;
}

/** Keep the values of `decl`'s enumerators for cove check --index (Program::enumerator_values). */
void Checker::keep_enum_values(const TagDecl &decl) {
    const std::vector<EnumeratorValue> &values = enum_values(decl);

    for (size_t i = 0; i < values.size(); i++) {
        const auto &[state, value, _] = values[i].value;
        auto &kept = _program.enumerator_values[&decl.enumerators[i]];

        if (state == State::Known) {
            kept = value;
        } else {
            kept = unknown_value(decl, i);
        }
    }
}

void Checker::open_enums() {
    for (const auto &module : _program.modules) {
        for (const TagDecl &decl : module->ast.all<TagDecl>()) {
            if (decl.kind == TagKind::Enum && decl.has_body) {
                _open_enums.insert(lower_tag(&decl)->tag);
            }
        }
    }

    _types.decide_enum = [this](TagInfo &tag) { decide_enum(tag); };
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

    const SemType *int_type = _types.builtin(BuiltinKind::Int);
    const SemType *type = nullptr;  // the underlying type, or why the first enumerator without a value has none
    WideInt low = 0;
    WideInt high = 0;

    for (const EnumeratorValue &value : enum_values(decl)) {
        type = type == nullptr && !value.in_c.has_value() ? value.type : type;
        low = std::min(low, value.in_c.value_or(0));
        high = std::max(high, value.in_c.value_or(0));
    }

    if (type == nullptr) {
        const MacroAnswer &answer =
            _program.c_reader->ask(*_at.module, enum_question(decl, value_of_width(low, high)));
        bool told = answer.problem.empty() && answer.value != nullptr;  // an error's recovery is no answer
        type = told ? answer.value : untold_underlying(_types, tag.name(), answer.problem);
    }

    // Outside the enum its constants are `int` when that holds every value, else of the enum's type (C23 6.7.3.3).
    tag.underlying = type;
    type = is_unknown(type) ? type : int_type;
    type = holds_integer(int_type, low) && holds_integer(int_type, high) ? type : _types.tag_type(tag);

    for (EnumeratorValue &value : _enum_values[&decl]) {
        value.type = type;
    }
}

/**
 * The C of `expr`, a part of what `question` asks about, an enumerator's value (spec 7.4), a macro's use
 * (constant_answer) or an operator beside a macro, which it marks (as_c_reads). `0` once the question is blocked.
 */
std::string Checker::written_constant(const Expr *expr, MacroQuestion &question) {
    if (question.blocking != nullptr) {
        return "0";
    }

    bool marked = question.checking != nullptr && question.checking->expr == expr;
    std::string mark(marked ? 1 : 0, OPERATOR_MARK);

    return mark + written_form(expr, question) + mark;
}

/** True if a part of `expr`, checked, or a type it names has a type that a type parameter decides. */
bool Checker::names_param(const Expr *expr) {
    if (expr == nullptr) {
        return false;
    }

    return type_param_in(expr->sem) != nullptr ||
           (expr->type != nullptr && type_param_in(lower_type(expr->type)) != nullptr) || names_param(expr->lhs) ||
           names_param(expr->rhs) || names_param(expr->cond) ||
           std::ranges::any_of(expr->args, [&](const Expr *arg) { return names_param(arg); });
}

/**
 * What stands for `expr` in a `standing` question where its own C is not written, else none: a value of unknown type
 * for what is not checked yet or has a type Cove cannot tell, unless a macro in it may be why; a stand-in for what C
 * does not have as written (own_form) and, but for a copy, for one of a known type with a type parameter in its parts,
 * but an operator that a macro takes apart, a value where that is one; and, where that holds the operator asked about,
 * the operand it is in, alone.
 */
std::optional<std::string> Checker::standing_operand(const Expr *expr, MacroQuestion &question) {
    const Checking *inner = nullptr;
    const Checking *at = question.checking;

    for (; at != nullptr && at->expr != expr; at = at->outer) {
        inner = at;
    }

    bool own = !own_form(expr).empty();

    if (at != nullptr) {
        return own && inner != nullptr ? std::optional("((" + written_constant(inner->expr, question) + "), __cove_any__)")
                                       : std::nullopt;
    }

    bool leaf = expr->kind <= ExprKind::NullptrLiteral || expr->kind == ExprKind::TypeArg;
    bool local = expr->kind == ExprKind::Name && names_c_local(expr->name) && !is_unknown(expr->sem);

    bool split = !own && question.split && operator_hold(expr) < POSTFIX_HOLD;

    if (!leaf && !split && (expr->sem == nullptr || (is_unknown(expr->sem) && (own || !uses_macro(expr))))) {
        question.block(question.folds ? expr->sem : nullptr);  // as `__builtin_inf()`, which clang folds

        return "__cove_any__";
    }

    // In a generic body, `self.len` of a `Box<T>` is an `int` in every copy, though C has no `self` to ask about.
    bool typed = _at.copy_args == nullptr && !own && !local && !leaf && !split && !holds_param(expr->sem) &&
                 holds_together(expr) && names_param(expr);

    if (!own && !local && !typed) {
        return std::nullopt;
    }

    // The stand-in of `sizeof(T)`, or of a `const` vector's lane, would hide a constant that clang folds.
    bool folded = question.folds && (local ? (expr->sem->quals & QUAL_CONST) != 0 : !runtime_operand(expr, true));
    question.block(folded ? _types.untold("a constant here has no C a question can write") : nullptr);
    std::string stand_in = written_stand_in(expr->sem, question);

    return is_value(expr) ? "(0, " + stand_in + ")" : stand_in;
}

/**
 * The C of `expr` for written_constant: as C writes it, its names by written_name, with the parentheses the program has
 * and no others, which a macro's expansion would show; what C does not have so (own_form) as a stand-in of its type,
 * noted where C may need its value (MacroQuestion::unwritten).
 */
std::string Checker::written_form(const Expr *expr, MacroQuestion &question) {
    auto text = [&](const Expr *part) { return written_constant(part, question); };
    auto type = [&](Type *written) { return written_type(written, question); };

    if (kept_as_written(expr)) {
        return expr->rare->macro_arg_text;  // as question_argument keeps it
    }

    Scoped unevaluated(question.unevaluated, question.unevaluated || expr->kind == ExprKind::SizeofExpr);

    if (std::optional<std::string> operand = question.standing ? standing_operand(expr, question) : std::nullopt) {
        return *operand;
    }

    std::string own = question.standing ? "" : own_form(expr);
    // No value of it is needed, only its type; a `standing` question holds operands that are not checked yet.
    bool typed = question.unevaluated || question.standing || runtime_operand(expr);
    bool member = !question.standing && expr->kind == ExprKind::Member &&
                  (is_unknown(expr->sem) || type_param_in(expr->lhs->sem) != nullptr);

    if (!own.empty() || (typed && member)) {
        question.unwritten = typed ? question.unwritten : " holds " + own;

        return written_stand_in(expr->sem, question);
    }

    switch (expr->kind) {
    case ExprKind::IntLiteral:
    case ExprKind::FloatLiteral:
    case ExprKind::CharLiteral:
    case ExprKind::BoolLiteral:
    case ExprKind::NullptrLiteral:
        return std::string(expr->text);
    case ExprKind::StringLiteral:
        return literal_text(*expr);
    case ExprKind::Name:
        return written_name(expr->name, question);
    case ExprKind::Call:
        return written_call(expr, question);
    case ExprKind::Paren:
        return "(" + text(expr->lhs) + ")";
    case ExprKind::Unary:
        return std::string(expr->op) + " " + text(expr->lhs);  // a space, as in `- -x`
    case ExprKind::PostIncDec:
        return text(expr->lhs) + std::string(expr->op);
    case ExprKind::Comma:
        return text(expr->lhs) + ", " + text(expr->rhs);
    case ExprKind::Binary:
    case ExprKind::Assign:
        return text(expr->lhs) + " " + std::string(expr->op) + " " + text(expr->rhs);
    case ExprKind::Conditional:
        return text(expr->cond) + " ? " + text(expr->lhs) + " : " + text(expr->rhs);
    case ExprKind::Index:
        return text(expr->lhs) + "[" + text(expr->rhs) + "]";
    case ExprKind::Cast:
        return "(" + type(expr->type) + ")" + text(expr->lhs);
    case ExprKind::SizeofExpr:
        return "sizeof " + text(expr->lhs);
    case ExprKind::SizeofType:
        return "sizeof(" + type(expr->type) + ")";
    case ExprKind::AlignofType:
        return "alignof(" + type(expr->type) + ")";
    case ExprKind::TypeArg:
        return type(expr->type);
    case ExprKind::Member:
        return (expr->auto_derefs == 0 ? text(expr->lhs) + std::string(expr->op)
                                       : arrow_object(text(expr->lhs), expr->auto_derefs) + "->") +
               (expr->access->composed_path.empty() ? "" : expr->access->composed_path + ".") +
               expr->access->member.name;
    case ExprKind::CompoundLiteral:
        return "(" + type(expr->type) + ")" + written_initializer(*expr->init, question);
    case ExprKind::MacroTokens:
    case ExprKind::Coalesce:
    case ExprKind::Chain:
        break;  // forms Cove does not write; MacroTokens is kept as written above
    }

    return "0";
}

/**
 * The C of the name `path` in a constant `question` asks about (written_constant): an enumerator as its value, cast to
 * its type, without which the question is blocked; a `constexpr` object by written_object; a C name as written, after
 * the locals its expansion names; any other Cove name as an `extern` object of its type, declared once, whose
 * address and size are the program's, or, where only its type is needed, a stand-in.
 */
std::string Checker::written_name(const NamePath &path, MacroQuestion &question) {
    if (const Enumerator *enumerator = path.to.sym() != nullptr ? path.to.sym()->enumerator : path.to.enumerator()) {
        const EnumeratorValue *value = built_value(*enumerator);
        bool valued = value != nullptr && value->in_c.has_value();
        const SemType *type = value != nullptr && !valued ? value->type : enumerator_type(*enumerator);
        question.exact &= valued && value->exact;

        return "((" + written_type(integer_type_of(type), "", question) + ")" +
               c_integer_text(valued ? *value->in_c : 0) + ")";
    }

    if (path.to.sym() == nullptr && !path.to.is_local()) {
        declare_expansion_locals(path, question);
        question.exact &= spelling_module(path.loc()) == _at.module;  // else its macro may be another one

        return path.segments.back().name;
    }

    if (question.standing && path.to.is_local()) {
        declare_expansion_local(path, path.segments.back().name, path.to, question);

        return path.segments.back().name;  // by which a macro may declare another
    }

    if (const Decl *object = constexpr_object(path)) {
        return written_object(*object, question);
    }

    const SemType *type = declared_type(path);
    const Decl *decl = path.to.sym() != nullptr ? path.to.sym()->decl : path.to.decl();
    const Param *param = path.to.param();
    const Type *written = decl != nullptr ? decl->type : param != nullptr ? param->type : nullptr;

    if (question.unevaluated || written == nullptr) {
        bool sized = type->kind != SemKind::Array || type->length;  // else its length is as the source writes it

        return written_stand_in(type, question, sized ? nullptr : written);
    }

    const void *object = decl != nullptr ? static_cast<const void *>(decl) : param;
    std::string name = "__cove_value_" + std::to_string(question.stand_in_count);
    auto [known, is_new] = question.objects.try_emplace(object, name);

    if (!is_new) {
        return known->second;
    }

    const Symbol *sym = path.to.sym();
    bool before = sym != nullptr && sym->loc.file == path.loc().file && sym->loc.offset < path.loc().offset;
    std::string value = before ? folded_value(type, decl, question) : "";  // clang has read the object's definition there
    question.stand_in_count++;
    question.add_value(is_plain(decl, param) && (type->kind != SemKind::Array || type->length || written->array_size));
    question.locals += value.empty() ? "    extern " : "    static ";
    question.locals += written_type(type, name, question, written) + value + ";\n";

    return name;
}

/**
 * ` = <initializer>` of the `const` object `decl` of type `type`, by which clang folds it, in a question that folds; else
 * empty. One that is no number or array of them, or without an initializer Cove has, as a macro's, blocks the question: what C initializes
 * it with is not what the source says.
 */
std::string Checker::folded_value(const SemType *type, const Decl *decl, MacroQuestion &question) {
    bool constant = question.folds && (type->quals & QUAL_CONST) != 0;
    const SemType *number = type->kind == SemKind::Array ? type->base : type;

    if (constant && decl != nullptr && decl->init != nullptr && is_arithmetic(number)) {
        return " = " + written_initializer(*decl->init, question);
    }

    question.block(constant ? _types.untold("a constant here has no C a question can write") : nullptr);

    return "";
}

/**
 * The length C gives an array of `element` that `list` completes, where Cove cannot count its items: libclang is asked
 * about the list with each designator, and each item that may be several, as the program writes it. Null where that
 * cannot be written or C rejects it, or where the list reaches one of PLACE_NAMES and may have a designator: then a
 * struct of more members than its elements does not take it.
 */
std::optional<uint64_t> Checker::asked_length(const SemType *element, const Initializer &list) {
    MacroQuestion question;
    question.subject = "an array's length";
    question.standing = true;
    question.counted = &list;
    question.locals = "    " + std::string(UNTOLD_VALUE) + "\n";
    question.block(type_param_in(element));
    element = _types.without_quals(element);  // clang takes no `{}` for an `atomic` scalar
    std::string object = "    " + c_declaration(element, "__cove_object__[]", true) + " = ";
    std::string text = written_initializer(list, question) + ";\n";
    add_cove_tags(element, true, question);
    auto aligns = [&](std::string_view word) {
        auto asks = [](const std::string &name) { return name.find("lignof") != std::string::npos; };
        return std::ranges::any_of(names_through(*_at.module, std::string(word)), asks);
    };
    question.exact &= !question.unaligned || std::ranges::none_of(c_identifiers(text), aligns);
    auto length_after = [&](const std::string &before, bool anywhere) {
        CQuestion asked = question.in_function(CQuestion::Kind::Value, before + object + text, question_parameters());
        asked.macros = anywhere ? refused_names() + (list.is_list ? "" : DATES) : "";
        const MacroAnswer &answer = _program.c_reader->ask(*_at.module, asked);
        return answer.value != nullptr && answer.problem.empty() ? answer.value->length : std::nullopt;
    };
    std::optional<uint64_t> length = question.blocking == nullptr ? length_after("", true) : std::nullopt;
    uint64_t here = length || question.blocking != nullptr ? 0 : length_after("", false).value_or(0);
    std::string members;

    for (uint64_t i = 0; here != 0 && here <= UINT16_MAX && i <= here; i++) {
        members += c_declaration(element, "__cove_member_" + std::to_string(i) + "__", true) + "; ";
    }

    return members.empty() ? length : length_after("    struct { " + members + "} __cove_members__ = " + text, false);
}

/**
 * The C of `init`, an initializer that a constant `question` needs (written_constant), or the list it counts, unchecked
 * yet, where `{}`, in C23 an item of any type, stands for each item that is surely one.
 */
std::string Checker::written_initializer(const Initializer &init, MacroQuestion &question) {
    std::string out = init.columns ? "{{" : "{";  // as the backend's initializer_text

    for (const InitItem &item : init.items) {
        for (const Designator &designator : item.designators) {
            check_expr(question.counted != nullptr ? designator.index : nullptr);
            Scoped whole(question.counted, nullptr);
            out += designator.composed_path.empty() ? "" : "." + designator.composed_path;
            out += designator.is_field ? "." + designator.field.name
                                       : "[" + written_constant(designator.index, question) + "]";
        }

        bool one = question.counted == &init && several_items(item.value->expr) == false;
        out += (item.designators.empty() ? "" : " = ") + (one ? "{}" : written_initializer(*item.value, question)) +
               (&item == &init.items.back() ? "" : ", ");  // a trailing one would split a macro's argument
    }

    return init.is_list ? out + (init.columns ? "}}" : "}") : written_constant(init.expr, question);
}

/**
 * The C of the `constexpr` object `object` in a constant `question` asks about: the value Cove knows, else the constant
 * the question declares for it once, with its initializer. A stand-in for one met in its own
 * initializer, a cycle C rejects.
 */
std::string Checker::written_object(const Decl &object, MacroQuestion &question) {
    if (object.init == nullptr || _constants_in_progress.contains(&object)) {
        return written_stand_in(decl_type(&object), question);
    }

    ConstantValue value = object_value(object);
    question.add_value(is_plain(&object, nullptr));
    std::string type = written_type(_types.without_quals(decl_type(&object)), "", question, object.type);
    auto [_, is_new] = question.objects.try_emplace(&object, "((" + type + ")" + c_integer_text(value.value) + ")");

    if (is_new && (value.state != State::Known || question.standing)) {
        Scoped evaluated(question.unevaluated, false);
        std::string name = "__cove_constant_" + std::to_string(question.objects.size()) + "__";
        question.objects[&object] = name;
        std::string declaration = written_type(decl_type(&object), name, question, object.type);
        _constants_in_progress.insert(&object);
        std::string text = written_initializer(*object.init, question);  // which adds the objects it names first
        _constants_in_progress.erase(&object);
        question.locals += "    constexpr " + declaration + " = " + text + ";\n";
    }

    return question.objects[&object];
}

/**
 * A stand-in lvalue of `type` in a constant `question` asks about, `(*(__cove_value_<n> *)0)`, which C takes only where
 * nothing is evaluated, as in `sizeof` (question_argument), exact only there; its typedef goes to `question`.
 */
std::string Checker::written_stand_in(const SemType *type, MacroQuestion &question, const Type *written) {
    std::string stand_in = "__cove_value_" + std::to_string(question.stand_in_count);
    question.add_stand_in(in_copy(type), "typedef " + written_type(type, stand_in, question, written) + ";\n");
    question.add_value(question.unevaluated, false);

    return "(*(" + stand_in + " *)0)";
}

/** The declared type of the Cove variable, function or parameter `path` names; unknown for any other name. */
const SemType *Checker::declared_type(const NamePath &path) {
    const Symbol *sym = path.to.sym();
    const Decl *decl = sym != nullptr ? sym->decl : path.to.decl();

    return decl != nullptr              ? decl_type(decl)
           : path.to.param() != nullptr ? param_type(*path.to.param())
                                        : _types.unknown();  // resolution reported it
}

/**
 * The C of `call`, a call of a C function or function-like macro, whose name another macro's call may give, as
 * `ID(f)(x)`, with each argument as written_constant writes it, after the locals its expansion names.
 */
std::string Checker::written_call(const Expr *call, MacroQuestion &question) {
    const Expr *callee = strip_parens(call->lhs);
    std::string text;

    if (callee->kind != ExprKind::Name) {
        text = written_constant(call->lhs, question) + "(";
    } else {
        const std::string &name = callee->name.segments.back().name;
        text = (call->lhs->kind == ExprKind::Paren ? "(" + name + ")" : name) + "(";  // `(M)(x)` calls no macro
        question.add_value(!callee->name.stringizes, false);  // a `#` reads the program's own text of an argument
        declare_expansion_locals(callee->name, question, call);
    }

    Scoped split(question.split, question.split || taken_apart(call) == call);

    // By index, so that an empty first argument keeps its comma.
    for (size_t i = 0; i < call->args.size(); i++) {
        text += (i == 0 ? "" : ", ") + written_constant(call->args[i], question);
    }

    return text + ")";
}

/**
 * The C declaration of `name` of `type`, or `type` as C spells it with an empty `name`, in a constant `question` asks
 * about, with its Cove tags added (add_value_tags); a placeholder, with the question blocked, for a type Cove cannot
 * tell or one a type parameter decides, as a blocked question is not asked. `written` is the type in the source, where
 * that is known (written_declarator).
 */
std::string Checker::written_type(const SemType *type, const std::string &name, MacroQuestion &question,
                                  const Type *written) {
    type = in_copy(type);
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

    return written != nullptr ? written_declarator(written, type, name, question) : c_declaration(type, name, true);
}

/** The C of the type `type`, as a constant `question` asks about (written_type). */
std::string Checker::written_type(Type *type, MacroQuestion &question) {
    return written_type(lower_type(type), "", question, type);
}

/**
 * The C declaration of `name` of the checked type `sem` as `type` writes it: a C typedef by its name, which alone has the
 * alignment its attributes give, and an array's length as a number or as written. Inexact for a form that may hide such
 * a typedef, as `typeof(x)`.
 */
std::string Checker::written_declarator(const Type *type, const SemType *sem, const std::string &name,
                                        MacroQuestion &question) {
    const NamePath &path = type->name;
    const Decl *alias = path.to.sym() != nullptr ? path.to.sym()->decl : path.to.decl();
    std::string quals = qualifiers_text(sem->quals, Spelling::C);  // those of the Cove typedefs it is named by too
    question.exact &= type->attrs.empty();

    if (type->kind == TypeKind::Array && sem->kind == SemKind::Array) {
        std::string length = sem->length ? std::to_string(*sem->length) : written_count(type->array_size, question);

        return written_declarator(type->base, sem->base, name + "[" + length + "]", question);
    }

    if (type->kind == TypeKind::Pointer && sem->kind == SemKind::Pointer) {
        bool grouped = type->base->kind == TypeKind::Array || type->base->kind == TypeKind::Function;
        std::string inner = "*" + quals + name;

        return written_declarator(type->base, sem->base, grouped ? "(" + inner + ")" : inner, question);
    }

    if (type->kind == TypeKind::Named && alias != nullptr && is_plain(alias, nullptr)) {
        return written_declarator(alias->type, sem, name, question);
    }

    bool named = type->kind == TypeKind::Named && alias == nullptr;

    if (named && path.to.c_name() != nullptr && type->rare->lanes.name.empty()) {
        return quals + path.segments.back().name + " " + name;
    }

    const Type *plain = type->kind == TypeKind::AtomicSpecifier ? type->base : type;
    question.exact &= !is_unknown(sem) && (named || plain->kind == TypeKind::Builtin ||
                                           plain->kind == TypeKind::Tag || plain->kind == TypeKind::Function);

    return c_declaration(sem, name, true);
}

/** The C of `count`, an array's length, a bit width or an alignment; `1`, inexact, where Cove cannot write it. */
std::string Checker::written_count(Expr *count, MacroQuestion &question) {
    if (std::optional<uint64_t> known = constant_count(count); known || count == nullptr) {
        return known ? std::to_string(*known) : "";
    }

    const Module *asked = std::exchange(_at.module, spelling_module(count->loc));
    check_expr(count);
    _at.module = asked;
    Scoped evaluated(question.unevaluated, false);
    const SemType *earlier = std::exchange(question.blocking, nullptr);
    std::string text = written_constant(count, question);
    bool told = std::exchange(question.blocking, earlier) == nullptr;
    question.exact &= told;

    return told ? text : "1";
}

} // namespace cove
