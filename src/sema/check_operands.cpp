// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <string_view>

#include "sema/check_internal.h"
#include "sema/fixes.h"
#include "support/diag.h"

// The operands C's operators take and the types they give (C23 6.5, spec 7.1), and what an operator may write to. The
// verdict is clang's: what it accepts with a warning or as an extension, as `void *` arithmetic, is no error. Cove is
// stricter on comparisons of a pointer (user decision, 2026-12-26).

namespace cove {

namespace {

/** What the rules tell apart of an operand's type, after array and function decay; a rule takes a set of them. */
enum OperandClass : uint16_t {
    INTEGER = 1 << 0,
    REAL = 1 << 1,
    COMPLEX = 1 << 2,
    OBJECT_POINTER = 1 << 3,  // `void *` included, on which clang calculates as on `char *`
    FUNCTION_POINTER = 1 << 4,
    NULLPTR = 1 << 5,
    INTEGER_LANES = 1 << 6,
    FLOAT_LANES = 1 << 7,
    MATRIX = 1 << 8,
    EXT_INTEGER_LANES = 1 << 9,  // beside INTEGER_LANES: a vector of clang's `ext_vector_type` (SemType::ext)
    EXT_FLOAT_LANES = 1 << 10,   // beside FLOAT_LANES
};

constexpr uint16_t NO_CLASS = 0;  // a structure, union or `void`, which no operator here takes
constexpr uint16_t ANY_CLASS = 0xffff;  // a type Cove cannot tell, which fits every rule
constexpr uint16_t NUMBER = INTEGER | REAL | COMPLEX;
constexpr uint16_t POINTER = OBJECT_POINTER | FUNCTION_POINTER;
constexpr uint16_t ADDRESS = POINTER | NULLPTR;
constexpr uint16_t LANES = INTEGER_LANES | FLOAT_LANES;
constexpr uint16_t EXT_LANES = EXT_INTEGER_LANES | EXT_FLOAT_LANES;

/** The type an operator gives, from its operands' after decay; an operand's own is without qualifiers. */
enum class ResultType : uint8_t { Common, Promoted, Left, Right, Pointee, Int, Compared, Distance };

/** Operands an operator takes together, and what it gives for them; `right` is ANY_CLASS for one operand. */
struct OperandRule {
    uint16_t left = NO_CLASS;
    uint16_t right = NO_CLASS;
    ResultType result = ResultType::Int;
};

struct OperatorRules {
    OperatorForm form;
    std::string_view op;
    std::string_view clause;
    std::string_view takes;  // the operands without vectors, as an error says it
    std::array<OperandRule, 4> rules;  // the first that fits decides
};

using enum ResultType;
using Form = OperatorForm;

// Two vectors, or a vector and a number, compute lane by lane (spec 7.11).
constexpr std::array<OperandRule, 4> ADDITION = {
    {{NUMBER | LANES, NUMBER | LANES, Common}, {POINTER, INTEGER, Left}, {INTEGER, POINTER, Right}}};
constexpr std::array<OperandRule, 4> SUBTRACTION = {
    {{NUMBER | LANES, NUMBER | LANES, Common}, {POINTER, INTEGER, Left}, {POINTER, POINTER, Distance}}};
constexpr std::array<OperandRule, 4> PRODUCT = {{{NUMBER | LANES, NUMBER | LANES, Common}}};
constexpr std::array<OperandRule, 4> BITS = {{{INTEGER | INTEGER_LANES, INTEGER | INTEGER_LANES, Common}}};
constexpr std::array<OperandRule, 4> SHIFT = {{{INTEGER | INTEGER_LANES, INTEGER | INTEGER_LANES, Promoted}}};
// A pointer beside an integer that is no null pointer constant is refused (operands_type).
constexpr std::array<OperandRule, 4> ORDER = {
    {{INTEGER | REAL | LANES, INTEGER | REAL | LANES, Compared}, {POINTER, POINTER | INTEGER, Compared},
     {INTEGER, POINTER, Compared}}};
constexpr std::array<OperandRule, 4> EQUALITY = {
    {{NUMBER | LANES, NUMBER | LANES, Compared}, {ADDRESS, ADDRESS | INTEGER, Compared},
     {INTEGER, ADDRESS, Compared}}};
constexpr std::array<OperandRule, 4> SIGN = {{{NUMBER | LANES | MATRIX, ANY_CLASS, Promoted}}};

// clang takes a vector here only if it, or the one beside it, is of `ext_vector_type` (spec 7.11).
constexpr std::array<OperandRule, 4> TRUTH = {{{NUMBER | ADDRESS, NUMBER | ADDRESS},
                                               {EXT_LANES, INTEGER | REAL | LANES},
                                               {INTEGER | REAL | LANES, EXT_LANES}}};
constexpr std::array<OperandRule, 4> STEP = {{{NUMBER | POINTER, ANY_CLASS, Left}}};

/** Every operator whose operands C judges by their types, compound assignments aside, which add to their operator's. */
constexpr auto OPERATORS = std::to_array<OperatorRules>({
    {Form::Binary, "*", "C23 6.5.6", "two numbers", PRODUCT},
    {Form::Binary, "/", "C23 6.5.6", "two numbers", PRODUCT},
    {Form::Binary, "%", "C23 6.5.6", "two integers", BITS},
    {Form::Binary, "+", "C23 6.5.7", "two numbers, or a pointer and an integer", ADDITION},
    {Form::Binary, "-", "C23 6.5.7", "two numbers, a pointer before an integer, or two pointers to compatible types",
     SUBTRACTION},
    {Form::Binary, "<<", "C23 6.5.8", "two integers", SHIFT},
    {Form::Binary, ">>", "C23 6.5.8", "two integers", SHIFT},
    {Form::Binary, "<", "C23 6.5.9", "two real numbers, or two pointers to compatible types", ORDER},
    {Form::Binary, "<=", "C23 6.5.9", "two real numbers, or two pointers to compatible types", ORDER},
    {Form::Binary, ">", "C23 6.5.9", "two real numbers, or two pointers to compatible types", ORDER},
    {Form::Binary, ">=", "C23 6.5.9", "two real numbers, or two pointers to compatible types", ORDER},
    {Form::Binary, "==", "C23 6.5.10",
     "two numbers, two pointers to compatible types, or a pointer and a 'void *' or null pointer", EQUALITY},
    {Form::Binary, "!=", "C23 6.5.10",
     "two numbers, two pointers to compatible types, or a pointer and a 'void *' or null pointer", EQUALITY},
    {Form::Binary, "&", "C23 6.5.11", "two integers", BITS},
    {Form::Binary, "^", "C23 6.5.12", "two integers", BITS},
    {Form::Binary, "|", "C23 6.5.13", "two integers", BITS},
    {Form::Binary, "&&", "C23 6.5.14", "two numbers or pointers", TRUTH},
    {Form::Binary, "||", "C23 6.5.15", "two numbers or pointers", TRUTH},
    {Form::Binary, "[]", "C23 6.5.3.2", "a pointer or an array and an integer, or an integer after a vector or matrix",
     {{{OBJECT_POINTER, INTEGER, Pointee}, {INTEGER, OBJECT_POINTER, Pointee}, {LANES | MATRIX, INTEGER, Left}}}},
    {Form::Prefix, "*", "C23 6.5.4.2", "a pointer", {{{POINTER, ANY_CLASS, Pointee}}}},
    {Form::Prefix, "+", "C23 6.5.4.3", "a number", SIGN},
    {Form::Prefix, "-", "C23 6.5.4.3", "a number", SIGN},
    {Form::Prefix, "~", "C23 6.5.4.3", "an integer",
     {{{INTEGER | COMPLEX | INTEGER_LANES, ANY_CLASS, Promoted}}}},
    {Form::Prefix, "!", "C23 6.5.4.3", "a number or a pointer",
     {{{NUMBER | ADDRESS | EXT_LANES, ANY_CLASS}}}},
    {Form::Prefix, "++", "C23 6.5.4.1", "a number or a pointer", STEP},
    {Form::Prefix, "--", "C23 6.5.4.1", "a number or a pointer", STEP},
    {Form::Postfix, "++", "C23 6.5.3.5", "a number or a pointer", STEP},
    {Form::Postfix, "--", "C23 6.5.3.5", "a number or a pointer", STEP},
    {Form::Condition, "?:", "C23 6.5.16", "a number or a pointer as its condition",
     {{{NUMBER | ADDRESS | EXT_INTEGER_LANES, ANY_CLASS}}}},
    {Form::Condition, "a condition", "C23 6.8.5, 6.8.6", "a number or a pointer",
     {{{NUMBER | ADDRESS, ANY_CLASS}}}},
    {Form::Condition, "switch", "C23 6.8.5.3", "an integer", {{{INTEGER, ANY_CLASS}}}},
});

/** The class of `type`, decayed; a type parameter bounded by ops::Float is a real number (spec 8.4). */
uint16_t operand_class(const SemType *type) {
    if (is_pointer(type)) {
        return type->base->kind == SemKind::Function ? FUNCTION_POINTER
               : is_unknown(type->base)              ? POINTER
                                                     : OBJECT_POINTER;
    }

    if (type->kind == SemKind::Vector) {
        return is_integer(type->base) ? INTEGER_LANES | (type->ext ? EXT_INTEGER_LANES : 0)
                                      : FLOAT_LANES | (type->ext ? EXT_FLOAT_LANES : 0);
    }

    if (type->kind == SemKind::Builtin || type->kind == SemKind::Tag || is_float_param(type)) {
        return is_integer(type) ? INTEGER : is_complex(type) ? COMPLEX : is_arithmetic(type) ? REAL : NO_CLASS;
    }

    // Unknown, a type parameter spec 8.4 judges, or several results, which spec 6.4 judges.
    return type->kind == SemKind::Nullptr  ? NULLPTR
           : type->kind == SemKind::Matrix ? MATRIX
           : is_half(type)                 ? REAL
                                           : ANY_CLASS;
}

/** The name of the macro that `expr` is a use of, or null. */
const Ident *macro_name(const Expr *expr) {
    const Expr *name = expr->kind == ExprKind::Call ? expr->lhs : expr;
    const CName *c = name->kind == ExprKind::Name ? name->name.to.c_name() : nullptr;

    return c != nullptr && c->kind == CKind::Macro ? &name->name.segments.back() : nullptr;
}

/** How many of the parentheses, brackets and braces in `text`, C's, it leaves open; a literal's own are none. */
int open_brackets(std::string_view text) {
    int open = 0;
    bool in_string = false;

    for (size_t i = 0; i < text.size(); i++) {
        char c = text[i];

        if (c == '\\') {
            i++;  // what it escapes, in a literal
        } else if (!text.substr(0, i).ends_with('\'') || !text.substr(i + 1).starts_with('\'')) {
            in_string = in_string != (c == '"');
            open += in_string ? 0 : c == '(' || c == '[' || c == '{' ? 1 : c == ')' || c == ']' || c == '}' ? -1 : 0;
        }
    }

    return open;
}

/** `value`, which is_value says is no object, as an error names it. */
std::string value_text(const Expr *value) {
    const Ident *macro = macro_name(value);

    return macro != nullptr ? "what '" + macro->name + "' expands to" : "a value";
}

/** How loose the expansion of the macro `expr` is a use of is; POSTFIX_HOLD for any other expression. */
char use_hold(const Expr *expr) {
    // A call, and a name whose expansion reads a local, by its own question's answer.
    const MacroAnswer *answer = macro_name(expr) != nullptr ? expr->rare->macro_answer : nullptr;
    const CName *macro = expr->kind == ExprKind::Name && uses_macro(expr) ? expr->name.to.c_name() : nullptr;

    return answer != nullptr ? answer->hold : macro != nullptr ? macro->hold : POSTFIX_HOLD;
}

/** What an expression is to an operator around it, once each macro in it is expanded, its arguments in. */
struct Grouped {
    char written = POSTFIX_HOLD;  // operator_hold, as Cove parsed it
    char hold = POSTFIX_HOLD;     // how loose it is
    const Expr *apart = nullptr;  // taken_apart
    bool comma = hold == COMMA_HOLD;  // one in it, as `a, b` in `c ? a, b : d`, may split it into several arguments
    bool told = true;  // its holds are from what C reads, not from a call C has no answer about

    /** Put in `part`, an operand or argument held by `by`; true if that takes it apart. */
    bool add(const Grouped &part, char by) {
        bool split = part.hold < by || (part.hold == by && by < PREFIX_HOLD);
        hold = split || by == BARE_HOLD ? std::min(hold, part.hold) : hold;
        comma = comma || part.comma;
        told = told && part.told;

        return split;
    }
};

Grouped grouped(const Expr *expr) {
    using enum ExprKind;

    char written = operator_hold(expr);
    char hold = std::min(written, use_hold(expr));
    bool postfix = expr->kind == PostIncDec || expr->kind == Member || expr->kind == Index ||
                   expr->kind == SizeofExpr || expr->kind == Call;

    // What C does not have as written is printed as a call or a list, which no operator around it takes a part of.
    if ((!postfix && hold == POSTFIX_HOLD) || !own_form(expr).empty()) {
        // A macro's name without a type, or a macro in a joined string, may still have a comma.
        return {.told = expr->kind == StringLiteral ? !uses_macro(expr) : !macro_name(expr) || !is_unknown(expr->sem)};
    }

    Grouped whole{written, hold};

    // A call of a macro by its expansion, or by one around it, which has what an argument expands to.
    if (expr->kind == Call && is_expansion_call(*expr)) {
        const MacroAnswer *answer = expr->rare->macro_answer;
        // Of a call C rejects with its arguments whole, as `(p + 1) % 2`, or that is not asked about alone, as
        // `ALONE(AT)(p)`, or of an argument without a stand-in, only the text tells.
        bool rejected = answer == nullptr || (answer->value == nullptr && !answer->problem.empty());
        whole = rejected ? Grouped{.written = written, .hold = COMMA_HOLD, .told = false} : whole;

        for (size_t i = 0; i < expr->args.size(); i++) {
            const Expr *arg = expr->args[i];
            bool untold = rejected || is_unknown(arg->sem) || type_param_in(arg->sem) != nullptr;
            bool answered = answer != nullptr && i < answer->holds.size();
            Grouped part = grouped(arg);
            bool split = whole.add(part, untold ? POSTFIX_HOLD : answered ? answer->holds[i] : NO_HOLD) || part.comma;
            whole.apart = whole.apart != nullptr ? whole.apart : split ? expr : part.apart;
        }

        return whole;
    }

    for (const Expr *operand : {expr->cond, expr->lhs, expr->kind != Index ? expr->rhs : nullptr}) {
        if (operand == nullptr) {
            continue;
        }

        bool conditional = expr->kind == Conditional;
        char by = postfix                               ? POSTFIX_HOLD
                  : conditional && operand == expr->lhs ? NO_HOLD  // between `?` and `:`
                  : conditional && operand == expr->rhs ? ASSIGNMENT_HOLD
                                                        : written;
        Grouped part = grouped(operand);
        bool split = whole.add(part, by);
        // One as loose as it is written is an operand as Cove parsed it, as `a + b` in `a + b + c`.
        split = split && part.hold < part.written;
        const Expr *apart = part.apart == nullptr && split ? operand : part.apart;
        whole.apart = whole.apart != nullptr ? whole.apart : apart;
    }

    return whole;
}

} // namespace

char operator_hold(const Expr *expr) {
    using enum ExprKind;

    if (expr->kind == Unary || expr->kind == Cast || expr->kind == SizeofExpr) {
        return PREFIX_HOLD;
    }

    return expr->kind == Binary        ? static_cast<char>(BINARY_HOLD + operator_precedence(expr->op))
           : expr->kind == Conditional ? BINARY_HOLD
           : expr->kind == Assign      ? ASSIGNMENT_HOLD
           : expr->kind == Comma       ? COMMA_HOLD
                                       : POSTFIX_HOLD;
}

bool after_error(const SemType *type) {
    return is_unknown(type) && type->spelling.empty() && type->reason.empty();
}

bool uses_macro(const Expr *expr) {
    if (expr == nullptr) {
        return false;
    }

    // A function-like macro's name alone is none.
    bool used = expr->kind == ExprKind::Call ? is_expansion_call(*expr)
                                             : macro_name(expr) != nullptr && !expr->name.to.c_name()->function_like;

    return used || uses_macro(expr->lhs) || uses_macro(expr->rhs) || uses_macro(expr->cond) ||
           std::ranges::any_of(expr->args, uses_macro);
}

bool holds_together(const Expr *expr) {
    Grouped whole = grouped(expr);

    return whole.hold == whole.written && whole.apart == nullptr;
}

/**
 * Whether `item`, a brace list's or null for a list, is several to C, by a macro's comma that nothing encloses, as in
 * `1, 2`; null where Cove cannot tell, as of `[5] = 1`, or an untyped macro.
 */
std::optional<bool> Checker::several_items(Expr *item) {
    auto whole = !uses_macro(item) ? Grouped{} : is_unknown(check_expr(item)) ? Grouped{.told = false} : grouped(item);

    return whole.told ? std::optional(whole.hold == COMMA_HOLD) : std::nullopt;
}

const Expr *taken_apart(const Expr *expr) {
    return grouped(expr).apart;
}

/**
 * True if `expr`, checked, is a value and no object C could write to or take the address of (C23 6.3.2.1); false for a
 * function. So is a macro's expansion C takes no address of, which may still be a bit-field: as_c_reads tells.
 */
bool is_value(const Expr *expr) {
    using enum ExprKind;
    expr = strip_parens(expr);

    if (macro_name(expr) != nullptr) {
        return !is_unknown(expr->sem) && !is_lvalue(expr);
    }

    if (expr->kind == Name) {
        const NamePath &name = expr->name;
        const Symbol *sym = name.to.sym();
        const CName *c = name.to.c_name();

        return name.to.enumerator() != nullptr || (sym != nullptr && sym->kind == SymbolKind::EnumConstant) ||
               (c != nullptr && c->kind == CKind::Constant);
    }

    if (expr->kind == Call) {
        return !is_unknown(expr->sem) && !is_expansion_call(*expr);
    }

    // An array's element is an object even where the array is part of a value; a vector's lane is part of the vector.
    bool lane = expr->kind == Index &&
                (expr->lhs->sem->kind == SemKind::Vector || expr->lhs->sem->kind == SemKind::Matrix);

    if (lane || (expr->kind == Member && expr->op != "->" && expr->auto_derefs == 0)) {
        return is_value(expr->lhs);
    }

    return expr->kind != Index && expr->kind != Member && expr->kind != CompoundLiteral &&
           expr->kind != StringLiteral && expr->kind != MacroTokens && (expr->kind != Unary || expr->op != "*");
}

bool is_lane(const Expr *object) {
    return object->swizzle || (object->kind == ExprKind::Index && object->lhs->sem->kind == SemKind::Vector);
}

std::string cast_example(const Expr *value, const std::optional<std::string> &source) {
    const Expr *bare = strip_parens(value);
    bool literal = bare->kind >= ExprKind::IntLiteral && bare->kind <= ExprKind::CharLiteral;
    bool named = bare->kind == ExprKind::Name && bare->name.type_args.empty() && bare->name.rare->head_type_args.empty();
    std::string text = literal ? std::string(bare->text) : named ? "" : "…";

    for (size_t i = 0; named && i < bare->name.segments.size(); i++) {
        text += (i == 0 ? "" : "::") + bare->name.segments[i].name;
    }

    text = literal || (named && !uses_macro(bare)) ? text : "(" + text + ")";

    return source ? ", as in '(" + *source + ")" + text + "'" : "";
}

std::string address_example(const Expr *value) {
    const Expr *e = strip_parens(value);
    std::string text = e->loc.file->text.substr(e->begin, e->end - e->begin);
    bool shown = is_lvalue(e) && !is_bit_field(e) && !uses_macro(e) && text.find('\n') == std::string::npos;

    return shown ? "'&" + text + "'" : "";
}

std::string object_example(const Expr *value, bool pointee) {
    const Expr *e = strip_parens(value);
    bool address = e->kind == ExprKind::Unary && e->op == "&";
    e = address ? strip_parens(e->lhs) : e;
    bool postfix = e->kind == ExprKind::Name || e->kind == ExprKind::Member || e->kind == ExprKind::Index ||
                   e->kind == ExprKind::Call;
    std::string text = e->loc.file->text.substr(e->begin, e->end - e->begin);
    // `.` after `a?.b` would read through a null pointer.
    bool shown = text.find('\n') == std::string::npos && text.find("?.") == std::string::npos;
    text = !shown ? "(…)" : postfix && !uses_macro(e) ? text : "(" + text + ")";

    return !address && (e->sem->kind == SemKind::Array || (pointee && is_pointer(e->sem))) ? "(*" + text + ")" : text;
}

namespace {

/**
 * Report the operands of `op`, of the types `left` and `right`, null for none, that `rules` does not take, leaving out
 * one Cove cannot tell the type of; `advice` is what to write instead, or "".
 */
void report_operands(const OperatorRules &rules, const std::string &op, const SemType *left, const SemType *right,
                     const Loc &loc, const std::string &advice) {
    bool compound = rules.form == Form::Binary && op != rules.op;
    std::string types;
    std::string spec;

    for (const SemType *type : {left, right}) {
        if (type == nullptr || (is_unknown(type) && operand_class(type) == ANY_CLASS)) {
            continue;
        }

        types += (types.empty() ? "'" : " and '") + describe_type(type) + "'";
        spec = type->kind == SemKind::Matrix ? ", spec 7.17" : type->kind == SemKind::Vector ? ", spec 7.11" : spec;
    }

    std::string takes(compound && (rules.op == "+" || rules.op == "-") ? "two numbers, or a pointer before an integer"
                                                                       : rules.takes);

    error(loc, (rules.op == "a condition" ? op : "'" + op + "'") + " takes " + takes + ", not " + types + advice + " (" +
                   (compound ? "C23 6.5.17.3" : std::string(rules.clause)) + spec + ")");
}

} // namespace

/**
 * What C makes of the operator being checked, whose rule its operands break as Cove reads them, where a macro may have C
 * group them otherwise or drop them: `2 * p` for `x[0]` is `2 * p[0]`, `*SUM` with `p + 1` for `SUM` is `*p + 1`. Null
 * where the error stands: no macro is about, or C has an error in the operator's own text. Else its type, or why Cove
 * cannot tell it. libclang is asked about the smallest expression that no macro and no operator around it takes apart:
 * out from the operator, up to what encloses it, as parentheses do, and on through each macro call that has it in an
 * argument. The test of a statement or a destructuring's target, in no expression, is `operand`, which `op` names.
 * `op` is "branches" for the types of the branches of a `?:`, "lanes" for two vectors' lane types and "pointers" for a
 * pointer from another type or a number, on which Cove is stricter than clang, as on a comparison; it is "a scalar" to
 * ask whether clang converts the number beside a vector to its lanes, also where no macro is about (spec 7.11). With
 * `told`, which gets the answer where the type is C's, no operand is in question, but the type of the expression, which
 * what encloses it does not change. In a copy being judged (Place::copy_args), the question has the copy's types and C
 * file.
 */
const SemType *Checker::as_c_reads(const Expr *operand, const std::string &op, const MacroAnswer **told) {
    const Expr *whole = _at.checking != nullptr ? _at.checking->expr : operand;
    MacroQuestion question;
    question.subject = "an operand beside a macro";
    question.locals = "    " + std::string(UNTOLD_VALUE) + "\n";
    question.standing = true;
    question.folds = op == "a scalar";
    question.checking = _at.checking;
    bool bare = true;      // an operator around it may take an operand of what is reached so far
    bool written = true;   // as an operand at each step

    for (const Checking *in = _at.checking; in != nullptr && in->outer != nullptr; in = in->outer) {
        const Expr *outer = in->outer->expr;
        bool argument = std::ranges::find(outer->args, in->expr) != outer->args.end();
        written = written && (argument || outer->lhs == in->expr || outer->rhs == in->expr || outer->cond == in->expr);
        bare = bare && written && !argument && outer->kind != ExprKind::Paren &&
               outer->kind != ExprKind::Coalesce && outer->kind != ExprKind::Chain &&
               (outer->kind != ExprKind::Index || outer->lhs == in->expr);

        if (argument && is_expansion_call(*outer)) {
            question.block(written ? nullptr : _types.untold("a macro decides what C reads here"));
            bare = true;
        } else if (told != nullptr && !bare) {
            break;
        }

        whole = bare ? outer : whole;
    }

    if (!uses_macro(whole) && !question.folds) {
        return nullptr;
    }

    whole = _at.checking == nullptr || uses_macro(whole) ? whole : _at.checking->expr;
    std::string text = written_constant(whole, question);

    if (question.blocking != nullptr) {
        // No question can hold a type parameter, but where no macro is around the operator or takes it apart, C groups
        // it as Cove does.
        if (!op.empty() && !question.folds && _at.checking != nullptr && whole == _at.checking->expr &&
            taken_apart(whole) == nullptr) {
            return nullptr;
        }

        return blocked_call_type(question.blocking, "a macro here");
    }

    // A statement's test, a destructuring's target and a call that may be no expression are asked about as statements.
    std::string mark(1, OPERATOR_MARK);
    std::string probe = _at.checking != nullptr ? text + ";"
                        : op == "="             ? mark + text + " = " + text + mark + ";"
                                                : mark + (op == "switch" ? op : "if") + " (" + text + ") {}" + mark;
    bool statement = _at.checking == nullptr || is_statement(whole);
    CQuestion asked = statement ? question.in_function(CQuestion::Kind::Statement, "    { " + probe + " }\n",
                                                       question_parameters())
                                : value_question(text, question, question_parameters());

    // Errors in Cove: a pointer and a number or another pointer type, of which clang warns, and two unlike lane types.
    bool compares = std::ranges::any_of(OPERATORS, [&](const OperatorRules &entry) {
        return entry.op == op && entry.rules[0].result == Compared;
    });
    bool stricter = compares || op == "branches" || op == "lanes" || op == "pointers" || question.folds;
    asked.warnings = stricter ? CWarnings::Stricter : CWarnings::None;

    size_t start = asked.text.find(OPERATOR_MARK);  // which every step out to `whole` writes
    size_t end = asked.text.find(OPERATOR_MARK, start + 1) - 1;  // less the first mark
    std::erase(asked.text, OPERATOR_MARK);
    size_t line_start = asked.text.rfind('\n', start) + 1;
    auto line = std::count(asked.text.begin(), asked.text.begin() + static_cast<ptrdiff_t>(start), '\n') + 1;

    // A copy's C has the headers of the module it goes into and the macros of its generic's (spec 8.5).
    const Module &reader = _at.copied_into != nullptr ? *_at.copied_into : *_at.module;
    asked.macros = module_macros(_program, *_at.module, {&reader}).save;
    const MacroAnswer &answer = _program.c_reader->ask(reader, asked);
    const SemType *untold = _types.untold("a macro decides which operands C gives this operator");
    bool sound = true;

    for (const MacroAnswer::Error &error : answer.errors) {
        size_t at = line_start + error.column - 1;

        // An error before the operator's line is of what the question declares, so C cannot judge the operator. One in
        // what an operand encloses, as a call's argument, is of another operator, which C judges first.
        if (error.line < line && !error.warning) {
            return untold;
        }

        if (error.line == line && at >= start && at < end &&
            open_brackets(std::string_view(asked.text).substr(start, at - start)) == 0) {
            return nullptr;
        }

        sound = sound && (error.warning || error.line > line);
    }

    // The later lines of a value's question ask only whether it has an address and is a null pointer.
    bool alone = !statement && whole == _at.checking->expr && sound && answer.value != nullptr;

    if (alone && told != nullptr) {
        *told = &answer;
    }

    return alone ? answer.value : untold;
}

/**
 * True if the pointers `a` and `b`, no null pointer constants, are to types C does not take as compatible, as `op`, a
 * comparison or `-`, needs them, qualifiers but `atomic` aside; `==` and `!=` take a `void *` beside any other.
 */
bool Checker::pointers_apart(const std::string &op, const SemType *a, const SemType *b) {
    if ((op == "==" || op == "!=") && (is_void(a->base) || is_void(b->base))) {
        return false;
    }

    return ((a->base->quals ^ b->base->quals) & QUAL_ATOMIC) != 0 ||
           compatible(_types.without_quals(a->base), _types.without_quals(b->base)) == Compatibility::No;
}

/**
 * The type `op` gives for the checked operands `left` and `right`, null for an operator of one operand, by the table of
 * C's rules (C23 6.5); null after an error at `loc`. An operand Cove cannot tell the type of fits any rule, and is the
 * result where its type decides that. For a compound assignment, `left` is the target, which takes the result. A
 * vector's type is the left one's here; vector_operator_type gives a comparison's (spec 7.11).
 */
const SemType *Checker::operands_type(OperatorForm form, const std::string &op, const Expr *left, const Expr *right,
                                      const Loc &loc) {
    bool compound = form == Form::Compound;
    std::string_view name = std::string_view(op).substr(0, op.size() - (compound ? 1 : 0));
    const OperatorRules &rules = *std::ranges::find_if(OPERATORS, [&](const OperatorRules &entry) {
        return entry.op == name && entry.form == (compound ? Form::Binary : form);
    });
    const SemType *a = _types.without_quals(_types.decayed(left->sem));
    const SemType *b = right != nullptr ? _types.without_quals(_types.decayed(right->sem)) : nullptr;

    // One cause, one error: nothing more where an operand has the silent unknown type an error leaves.
    for (const SemType *type : {a, b}) {
        if (type != nullptr && after_error(type)) {
            return type;
        }
    }

    uint16_t a_class = operand_class(a);
    uint16_t b_class = b != nullptr ? operand_class(b) : ANY_CLASS;
    const OperandRule *taken = nullptr;
    bool ambiguous = false;

    // The target takes the result: `v += w` no vector in a number, `n += p` no pointer but in a `bool`, `p -= q` no
    // number in a pointer.
    auto stored = [&](const OperandRule &rule) {
        bool to_bool = a->kind == SemKind::Builtin && a->builtin == BuiltinKind::Bool;
        bool lanes = b != nullptr && b->kind == SemKind::Vector && (a_class & LANES) == 0;

        return !lanes && rule.result != Distance && (rule.result != Right || to_bool || a_class == ANY_CLASS);
    };

    for (const OperandRule &rule : rules.rules) {
        if ((rule.left & a_class) != 0 && (rule.right & b_class) != 0 && (!compound || stored(rule))) {
            ambiguous = ambiguous || (taken != nullptr && taken->result != rule.result);
            taken = taken != nullptr ? taken : &rule;
        }
    }

    const SemType *pointer = is_pointer(a) ? a : b != nullptr && is_pointer(b) ? b : nullptr;
    bool compared = taken != nullptr && taken->result == Compared;
    // A pointer compares with an integer that is a null pointer constant, stricter than clang, which only warns.
    bool no_null = compared && ((b_class == INTEGER && (a_class & ~ADDRESS) == 0 && null_pointer_constant(right) == false) ||
                                (a_class == INTEGER && (b_class & ~ADDRESS) == 0 && null_pointer_constant(left) == false));
    // `p - q` and `p == q` need pointers to one type, which a copy decides for a `T *`; a comparison also takes a null
    // pointer constant.
    bool pointers = taken != nullptr && (compared || taken->result == Distance) && is_pointer(a) && is_pointer(b) &&
                    !(compared && (null_pointer_constant(left) != false || null_pointer_constant(right) != false));
    bool by_copy = pointers && (holds_param(a) || holds_param(b));
    bool apart = pointers && !by_copy && pointers_apart(op, a, b);

    if (by_copy) {
        add_copy_need({.target = a, .loc = loc, .value = b, .op = op});
    }

    if (taken == nullptr || apart || no_null) {
        if (const SemType *read = as_c_reads(left, op)) {
            return read;
        }

        // The advice casts the integer to the pointer's type, the `void *`, or else the right operand to the left's type.
        bool cast_left = apart ? is_void(a->base) : pointer != a;
        bool advised = compared && pointer != nullptr;
        std::string advice;

        if (advised) {
            auto source = [&](const SemType *type) { return source_type(_program, *_at.module, type); };
            bool alike = describe_type(a) == describe_type(b) && source(a) && source(b);  // of two modules
            advice = (alike ? ", which are '" + *source(a) + "' and '" + *source(b) + "'" : "") +
                     "; cast one first" + cast_example(cast_left ? left : right, source(cast_left ? b : a));
        }

        report_operands(rules, op, a, b, loc, advice);
        note_operands(form, op, left, right, loc);

        return nullptr;
    }

    // C23 6.5.17.3 allows it, but clang does not compile it.
    if (compound && is_pointer(a) && (left->sem->quals & QUAL_ATOMIC) != 0) {
        if (const SemType *read = as_c_reads(left, op)) {
            return read;
        }

        error(loc, "clang does not compile '" + op + "' on the 'atomic' pointer '" + describe_type(left->sem) +
                       "': write '=' and '" + std::string(name) + "', which read and write it in two steps, or call " +
                       (name == "+" ? "'atomic_fetch_add'" : "'atomic_fetch_sub'") + " of \"stdatomic.h\" (spec 7.1)");

        return nullptr;
    }

    // A step over a pointee, by `+`, `-`, `[]`, `++` or `--`, needs it complete (spec 2.4).
    bool steps = taken->result != Int && !compared && !(form == Form::Prefix && op == "*");

    if (steps && pointer != nullptr &&
        (report_pointer_step(pointer, loc) ||
         (taken->result == Distance && report_pointer_step(b, loc)))) {
        return nullptr;
    }

    if (ambiguous) {
        return is_unknown(a) ? a : b;
    }

    // A comparison's lane mask, which vector_operator_type gives for the comparisons themselves.
    if (const SemType *lanes = a->kind == SemKind::Vector ? a : b;
        (taken->result == Int || compared) && lanes != nullptr && lanes->kind == SemKind::Vector) {
        return _types.lane_mask(_types.vector(lanes->base, lanes->lanes, true));
    }

    if (a->kind == SemKind::Vector || a->kind == SemKind::Matrix) {
        return a;
    }

    switch (taken->result) {
    case Common:
        return _types.common_arithmetic(a, b);
    case Promoted:
        return _types.promoted(a);
    case Left:
        return a;
    case Right:
        return b;
    case Pointee:
        return pointer != nullptr ? pointer->base : is_unknown(a) ? a : b;
    case Distance:
        return _types.builtin(BuiltinKind::Long);  // LP64's `ptrdiff_t`, which every target Cove has (spec 2.7)
    case Int:
    case Compared:
        break;
    }

    return _types.builtin(BuiltinKind::Int);
}

/**
 * After the error at `loc` that `op` does not take the operands `left` and `right`, as operands_type has them:
 * note_element for each that is a `p[i]`. It solves the error if `op` may write to it, operands_type takes a stand-in
 * of the element's type, and no operand is a vector, a matrix or of a `T`, which have rules besides C's.
 */
void Checker::note_operands(OperatorForm form, const std::string &op, const Expr *left, const Expr *right,
                            const Loc &loc) {
    bool writes = form == Form::Compound || op == "++" || op == "--";
    auto by_c = [](const SemType *t) { return (operand_class(t) & (LANES | MATRIX)) == 0 && !holds_param(t); };

    for (const Expr *operand : {left, right}) {
        if (const SemType *element = pointed_element(operand)) {
            Expr meant = *strip_parens(operand);
            meant.made = true;  // so it has no pointed_element
            meant.sem = element;
            const Expr *a = operand == left ? &meant : left;
            const Expr *b = operand == left ? right : &meant;
            std::string held;  // what the check of the stand-in reports, in a report of its own, is dropped
            std::optional<DiagnosticReport> aside(std::in_place, &held);
            bool fits = (!writes || operand != left || modifiable(element)) && by_c(a->sem) &&
                        (b == nullptr || by_c(b->sem)) &&
                        !is_unknown(operands_type(form, op, a, b, loc)) && held.empty();
            aside.reset();
            note_element(operand, loc, fits);
        }
    }
}

/**
 * Report `cast`, at its `(`, when C casts no value of `operand`'s type to `type`, a number or a pointer (C23 6.5.5). A
 * cast to `void` takes any operand, and one between a vector and another type keeps its bytes (spec 7.11), which the C
 * compiler judges; a structure's or union's is check_record_cast's.
 */
void Checker::check_scalar_cast(const Expr *cast, const SemType *operand, const SemType *type) {
    const SemType *from = _types.without_quals(_types.decayed(operand));
    uint16_t source = operand_class(from);
    uint16_t target = operand_class(type);
    bool to_bool = type->kind == SemKind::Builtin && type->builtin == BuiltinKind::Bool;
    bool taken = ((source | target) & LANES) != 0 ? source != NO_CLASS
                 : (target & POINTER) != 0        ? (source & (INTEGER | ADDRESS)) != 0
                 : (target & INTEGER) != 0        ? (source & (NUMBER | POINTER)) != 0 || (source == NULLPTR && to_bool)
                 : target == NULLPTR              ? (source & NULLPTR) != 0
                                                  : (source & NUMBER) != 0;

    if (!taken && as_c_reads() == nullptr) {
        error(cast->loc, "cannot cast '" + describe_type(from) + "' to '" + describe_type(type) +
                             "': a cast converts a number to a number, an integer, a pointer or 'nullptr' to a "
                             "pointer, a pointer to an integer, and 'nullptr' to 'bool' (C23 6.5.5)");
    }
}

/**
 * Check what `op`, an assignment, `++` or `--` at `loc`, writes to, the checked `target` (C23 6.3.2.1, `clause`): an
 * lvalue, no array or function, and nothing `const`, a member it holds included. True after an error.
 */
bool Checker::check_written(const Expr *target, const std::string &op, const std::string &clause, const Loc &loc) {
    const Expr *written = strip_parens(target);
    // `v.xy = w` stores into the lanes of `v` (spec 7.11); any other write through a swizzle of several is an error.
    bool several = lane_group_of(written) == written && op.ends_with('=');
    const SemType *type = several ? member_object(written) : target->sem;

    if (reject_lane_group_operation(several ? written->lhs : written, op)) {
        return true;
    }

    note_assigned(target->sem, loc);

    auto shown = [&] { return "'" + describe_type(type) + "'"; };
    std::string refused = after_error(type)                       ? ""
                          : is_value(written)                     ? value_text(written)
                          : type->kind == SemKind::Array          ? "the array type " + shown()
                          : type->kind == SemKind::Function       ? "the function type " + shown()
                          : is_void(type)                         ? "the type " + shown()
                          : is_unknown(type) || modifiable(type)  ? ""
                          : (type->quals & QUAL_CONST) != 0       ? "an object of type " + shown()
                                                                  : shown() + ", which has a 'const' member";

    if (refused.empty() || as_c_reads(target, op) != nullptr) {
        return false;
    }

    error(loc, "'" + op + "' cannot write to " + refused + " (" + clause + ")");

    return true;
}

/**
 * Report `&`, `typeof`, or `sizeof` with its operand's size asked, of what has none to give: a value, a bit-field, and
 * for `&` a vector's lane, which clang gives no address (C23 6.5.4.2, 6.5.4.4, spec 7.11). True after an error.
 */
bool Checker::reject_unaddressable(const Expr *operand, const std::string &op, const Loc &loc) {
    const Expr *object = strip_parens(operand);
    object = object->kind == ExprKind::Chain ? strip_parens(object->lhs) : object;  // `&p?.x` is `&p->x` (spec 4.4)
    bool address = op == "&";
    bool lane = is_lane(object);
    std::string what = is_bit_field(object)          ? "a bit-field"
                       : address && lane             ? "a vector's lane"
                       : address && is_value(object) ? value_text(object)
                                                     : "";

    if (what.empty() || as_c_reads() != nullptr) {
        return false;
    }

    error(loc, "'" + op + "' does not take " + what +
                   (address          ? ", which has no address (C23 6.5.4.2"
                    : op == "sizeof" ? " (C23 6.5.4.4"
                                     : " (C23 6.7.3.6") +
                   (address && lane ? ", spec 7.11)" : ")"));

    return true;
}

} // namespace cove
