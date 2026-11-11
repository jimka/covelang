#include <array>
#include <utility>

#include "parse/parser_internal.h"

namespace cove {

namespace {

/**
 * Binary operators and their precedence, lowest first, following the grammar of C23 6.5.
 *
 * The numbers only encode relative order for precedence climbing; any increasing sequence would do.
 */
constexpr std::array<std::pair<std::string_view, int>, 18> BINARY_PRECEDENCE = {{
    {"||", 1},
    {"&&", 2},
    {"|", 3},
    {"^", 4},
    {"&", 5},
    {"==", 6},
    {"!=", 6},
    {"<", 7},
    {">", 7},
    {"<=", 7},
    {">=", 7},
    {"<<", 8},
    {">>", 8},
    {"+", 9},
    {"-", 9},
    {"*", 10},
    {"/", 10},
    {"%", 10},
}};

/** The lowest binary precedence; parse_binary starts here. */
constexpr int LOWEST_BINARY_PRECEDENCE = 1;

constexpr auto ASSIGNMENT_OPERATORS = std::to_array<std::string_view>({
    "=", "*=", "/=", "%=", "+=", "-=", "<<=", ">>=", "&=", "^=", "|=",
});

constexpr auto PREFIX_OPERATORS = std::to_array<std::string_view>({"&", "*", "+", "-", "~", "!"});

int binary_precedence(const Token &tok) {
    if (tok.kind != TokenKind::Punct) {
        return -1;
    }

    for (const auto &[op, precedence] : BINARY_PRECEDENCE) {
        if (tok.text == op) {
            return precedence;
        }
    }

    return -1;
}

template <size_t N>
bool is_one_of(const Token &tok, const std::array<std::string_view, N> &ops) {
    for (std::string_view op : ops) {
        if (tok.is(op)) {
            return true;
        }
    }

    return false;
}

/** Remove C23 digit separators: `1'000'000` -> `1000000`. Older C compilers reject them, and they carry no meaning. */
std::string strip_digit_separators(std::string_view text) {
    std::string out;

    for (char c : text) {
        if (c != '\'') {
            out += c;
        }
    }

    return out;
}

bool is_float_literal(const std::string &text) {
    bool hex = text.size() > 1 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X');

    if (hex) {
        return text.find_first_of(".pP") != std::string::npos;
    }

    return text.find_first_of(".eE") != std::string::npos;
}

} // namespace

/** expression := assignment (, assignment)* */
Expr *Parser::parse_expression() {
    Expr *expr = parse_assignment();

    while (at(",")) {
        Expr *comma = _ast.new_expr(ExprKind::Comma, advance().loc);
        comma->lhs = expr;
        comma->rhs = parse_assignment();
        expr = comma;
    }

    return expr;
}

/** assignment := conditional (assign-op assignment)? */
Expr *Parser::parse_assignment() {
    Expr *lhs = parse_conditional();

    if (!is_one_of(peek(), ASSIGNMENT_OPERATORS)) {
        return lhs;
    }

    const Token &op = advance();
    Expr *assign = _ast.new_expr(ExprKind::Assign, op.loc);
    assign->op = std::string(op.text);
    assign->lhs = lhs;
    assign->rhs = parse_assignment();

    return assign;
}

/** conditional := binary (? expression : conditional)? */
Expr *Parser::parse_conditional() {
    Expr *cond = parse_binary(LOWEST_BINARY_PRECEDENCE);

    if (!at("?")) {
        return cond;
    }

    Expr *expr = _ast.new_expr(ExprKind::Conditional, advance().loc);
    expr->cond = cond;
    expr->lhs = parse_expression();
    expect(":", "in conditional expression");
    expr->rhs = parse_conditional();

    return expr;
}

/** Precedence climbing over the binary operators; all are left-associative. */
Expr *Parser::parse_binary(int min_precedence) {
    Expr *lhs = parse_cast();

    while (true) {
        int precedence = binary_precedence(peek());

        if (precedence < min_precedence) {
            return lhs;
        }

        const Token &op = advance();
        Expr *binary = _ast.new_expr(ExprKind::Binary, op.loc);
        binary->op = std::string(op.text);
        binary->lhs = lhs;
        binary->rhs = parse_binary(precedence + 1);
        lhs = binary;
    }
}

/** cast := ( type-name ) cast | ( type-name ) { initializers } postfix* | unary */
Expr *Parser::parse_cast() {
    bool type_in_parens = at("(") && (at_type_name_start(1) || at_compound_literal_shape(0));

    if (!type_in_parens) {
        return parse_unary();
    }

    Loc loc = advance().loc;
    Type *type = parse_type_name(true);

    // `(int, Error) f(void);` at block scope reads as a cast up to the `,` (spec 6.2).
    if (at(",")) {
        fail_here(std::string(RETURN_LIST_PLACEMENT));
    }

    expect(")", "after the type name");

    if (at("{")) {
        return parse_postfix_tail(parse_compound_literal(type, loc));
    }

    Expr *cast = _ast.new_expr(ExprKind::Cast, loc);
    cast->type = type;
    cast->lhs = parse_cast();

    return cast;
}

Expr *Parser::parse_compound_literal(Type *type, const Loc &loc) {
    Expr *literal = _ast.new_expr(ExprKind::CompoundLiteral, loc);
    literal->type = type;
    literal->init = parse_initializer_list();

    return literal;
}

Expr *Parser::parse_unary() {
    if (at("++") || at("--")) {
        const Token &op = advance();
        Expr *expr = _ast.new_expr(ExprKind::Unary, op.loc);
        expr->op = std::string(op.text);
        expr->lhs = parse_unary();

        return expr;
    }

    if (is_one_of(peek(), PREFIX_OPERATORS)) {
        const Token &op = advance();
        Expr *expr = _ast.new_expr(ExprKind::Unary, op.loc);
        expr->op = std::string(op.text);
        expr->lhs = parse_cast();

        return expr;
    }

    if (at("sizeof")) {
        return parse_sizeof();
    }

    if (at("alignof") || at("_Alignof")) {
        return parse_alignof();
    }

    return parse_postfix_tail(parse_primary());
}

/** sizeof unary | sizeof ( type-name ) | sizeof ( type-name ) { ... } */
Expr *Parser::parse_sizeof() {
    Loc loc = advance().loc;
    bool type_in_parens = at("(") && (at_type_name_start(1) || at_compound_literal_shape(0));

    if (!type_in_parens) {
        Expr *expr = _ast.new_expr(ExprKind::SizeofExpr, loc);
        expr->lhs = parse_unary();

        return expr;
    }

    Loc paren_loc = advance().loc;
    Type *type = parse_type_name(true);
    expect(")", "after the type name");

    if (at("{")) {
        Expr *expr = _ast.new_expr(ExprKind::SizeofExpr, loc);
        expr->lhs = parse_postfix_tail(parse_compound_literal(type, paren_loc));

        return expr;
    }

    Expr *expr = _ast.new_expr(ExprKind::SizeofType, loc);
    expr->type = type;

    return expr;
}

Expr *Parser::parse_alignof() {
    Expr *expr = _ast.new_expr(ExprKind::AlignofType, advance().loc);
    expect("(", "after alignof");
    expr->type = parse_type_name(true);
    expect(")", "after the type name");

    return expr;
}

/** Apply postfix operators: indexing, calls, member access and post-increment/decrement. */
Expr *Parser::parse_postfix_tail(Expr *expr) {
    while (true) {
        Loc loc = peek().loc;

        if (accept("[")) {
            Expr *index = _ast.new_expr(ExprKind::Index, loc);
            index->lhs = expr;
            index->rhs = parse_expression();
            expect("]", "to close the subscript");
            expr = index;
        } else if (accept("(")) {
            Expr *call = _ast.new_expr(ExprKind::Call, loc);
            call->lhs = expr;

            while (!at(")")) {
                call->args.push_back(parse_assignment());

                if (!accept(",")) {
                    break;
                }
            }

            expect(")", "to close the argument list");
            expr = call;
        } else if (at(".") || at("->")) {
            Expr *member = _ast.new_expr(ExprKind::Member, loc);
            member->op = std::string(advance().text);
            member->lhs = expr;
            member->member = expect_identifier("a member name");
            expr = member;
        } else if (at("++") || at("--")) {
            Expr *post = _ast.new_expr(ExprKind::PostIncDec, loc);
            post->op = std::string(advance().text);
            post->lhs = expr;
            expr = post;
        } else {
            return expr;
        }
    }
}

Expr *Parser::parse_primary() {
    const Token &tok = peek();
    reject_unsupported_keyword();

    if (tok.is("(")) {
        Expr *paren = _ast.new_expr(ExprKind::Paren, advance().loc);
        paren->lhs = parse_expression();
        expect(")", "to close the parenthesized expression");

        return paren;
    }

    if (tok.kind == TokenKind::Number) {
        return parse_number();
    }

    if (tok.kind == TokenKind::StringLiteral) {
        return parse_string();
    }

    if (tok.kind == TokenKind::CharLiteral || tok.is("true") || tok.is("false") || tok.is("nullptr")) {
        ExprKind kind = tok.kind == TokenKind::CharLiteral ? ExprKind::CharLiteral
                        : tok.is("nullptr")                ? ExprKind::NullptrLiteral
                                                           : ExprKind::BoolLiteral;
        Expr *literal = _ast.new_expr(kind, tok.loc);
        literal->text = std::string(advance().text);

        return literal;
    }

    if (tok.is("_Generic")) {
        return parse_generic();
    }

    if (tok.is("self")) {
        return parse_self();
    }

    // `Self::new()` names an impl function of the impl's struct (spec 3.1, 3.4); a lone `Self` is a type, not a value.
    if (tok.kind == TokenKind::Identifier || (tok.is("Self") && at("::", 1))) {
        Expr *name = _ast.new_expr(ExprKind::Name, tok.loc);
        name->name = parse_name_path();

        return name;
    }

    fail_here("expected an expression, found " +
              std::string(tok.kind == TokenKind::Eof ? "end of file" : "'" + std::string(tok.text) + "'"));
}

Expr *Parser::parse_number() {
    const Token &tok = advance();
    std::string text = strip_digit_separators(tok.text);
    Expr *literal = _ast.new_expr(is_float_literal(text) ? ExprKind::FloatLiteral : ExprKind::IntLiteral, tok.loc);
    literal->text = std::move(text);

    return literal;
}

/** Adjacent string literals concatenate; they are kept as separate pieces separated by spaces. */
Expr *Parser::parse_string() {
    Expr *literal = _ast.new_expr(ExprKind::StringLiteral, peek().loc);

    while (peek().kind == TokenKind::StringLiteral) {
        literal->text += (literal->text.empty() ? "" : " ") + std::string(advance().text);
    }

    return literal;
}

/** Parse `self` (spec 3.1): a name for the method's generated first parameter. */
Expr *Parser::parse_self() {
    const Token &tok = peek();

    if (_self_scope == SelfScope::StaticBody) {
        fail(tok.loc, "'self' cannot be used in a static function (spec 3.1)");
    }

    if (_self_scope != SelfScope::MethodBody) {
        fail(tok.loc, "'self' can only be used inside a method (spec 3.1)");
    }

    Expr *name = _ast.new_expr(ExprKind::Name, tok.loc);
    name->name.segments.push_back(Ident{"self", advance().loc});

    return name;
}

/** _Generic ( assignment , (type-name | default) : assignment, ... ) */
Expr *Parser::parse_generic() {
    Expr *generic = _ast.new_expr(ExprKind::Generic, advance().loc);
    expect("(", "after _Generic");
    generic->lhs = parse_assignment();

    while (accept(",")) {
        GenericAssoc assoc;

        if (!accept("default")) {
            assoc.type = parse_type_name(false);
        }

        expect(":", "after the _Generic association type");
        assoc.expr = parse_assignment();
        generic->assocs.push_back(assoc);
    }

    expect(")", "to close _Generic");

    return generic;
}

} // namespace cove
