// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <algorithm>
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

} // namespace

int operator_precedence(std::string_view op) {
    const auto *found = std::ranges::find(BINARY_PRECEDENCE, op, &std::pair<std::string_view, int>::first);

    return found != BINARY_PRECEDENCE.end() ? found->second : 0;
}

namespace {

/** The lowest binary precedence; parse_binary starts here. */
constexpr int LOWEST_BINARY_PRECEDENCE = 1;

constexpr auto ASSIGNMENT_OPERATORS = std::to_array<std::string_view>({
    "=", "*=", "/=", "%=", "+=", "-=", "<<=", ">>=", "&=", "^=", "|=",
});

constexpr auto PREFIX_OPERATORS = std::to_array<std::string_view>({"&", "*", "+", "-", "~", "!"});

int binary_precedence(const Token &tok) {
    int precedence = tok.kind == TokenKind::Punct ? operator_precedence(tok.text) : 0;

    return precedence == 0 ? -1 : precedence;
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

} // namespace

/** Set the extent of `expr`, whose last token was just read: from its own place or its first operand's (Expr::begin). */
Expr *Parser::finish(Expr *expr) const {
    const Expr *first = expr->kind == ExprKind::Conditional ? expr->cond : expr->lhs;
    expr->begin = first != nullptr ? std::min(expr->loc.offset, first->begin) : expr->loc.offset;
    expr->end = std::max(expr->begin, previous_end());

    return expr;
}

/** expression := assignment (, assignment)* */
Expr *Parser::parse_expression() {
    Expr *expr = parse_assignment();
    const Nested chain(_depth, _depth);

    while (at(",")) {
        _depth++;
        Expr *comma = _ast.make<Expr>(ExprKind::Comma, advance().loc);
        comma->lhs = expr;
        throw_away(expr);
        comma->rhs = parse_assignment();
        expr = finish(comma);
    }

    return expr;
}

/** assignment := conditional (assign-op assignment)? */
Expr *Parser::parse_assignment() {
    const Nested level(_depth, _depth + 1);
    Expr *lhs = parse_conditional();

    if (!(peek().kind == TokenKind::Punct && contains(ASSIGNMENT_OPERATORS, peek().text))) {
        return lhs;
    }

    const Token &op = advance();
    Expr *assign = _ast.make<Expr>(ExprKind::Assign, op.loc);
    assign->op = op.text;
    assign->lhs = lhs;
    assign->rhs = parse_assignment();

    return finish(assign);
}

/** conditional := coalesce (? expression : conditional)? */
Expr *Parser::parse_conditional() {
    Expr *cond = parse_coalesce();

    if (!at("?")) {
        return cond;
    }

    const Nested level(_depth, _depth + 1);
    Expr *expr = _ast.make<Expr>(ExprKind::Conditional, advance().loc);
    expr->cond = cond;

    if (at(":")) {
        fail_here("'?:' with its middle left out is GCC's, not Cove's: write 'a ? a : b', or 'a ?? b' for a pointer "
                  "(spec 7.1)");
    }

    expr->lhs = parse_expression();
    mark(_pos, TokenRole::Spaced);
    expect(":", "in conditional expression");
    expr->rhs = parse_conditional();

    return finish(expr);
}

/** coalesce := binary (?? coalesce)?, right-associative, between `||` and `?:` (spec 4.4). */
Expr *Parser::parse_coalesce() {
    Expr *lhs = parse_binary(LOWEST_BINARY_PRECEDENCE);

    if (!at("??")) {
        return lhs;
    }

    if (!_in_body) {
        fail_here(std::string(NULL_SAFE_PLACEMENT));
    }

    const Nested level(_depth, _depth + 1);
    Expr *coalesce = _ast.make<Expr>(ExprKind::Coalesce, advance().loc);
    coalesce->lhs = lhs;
    lhs->any_chain_value = true;
    coalesce->rhs = parse_coalesce();

    return finish(coalesce);
}

/** Precedence climbing over the binary operators; all are left-associative. */
Expr *Parser::parse_binary(int min_precedence) {
    Expr *lhs = parse_cast();
    const Nested chain(_depth, _depth);

    while (true) {
        int precedence = binary_precedence(peek());

        if (precedence < min_precedence) {
            return lhs;
        }

        _depth++;
        const Token &op = advance();
        Expr *binary = _ast.make<Expr>(ExprKind::Binary, op.loc);
        binary->op = op.text;
        binary->lhs = lhs;
        binary->rhs = parse_binary(precedence + 1);
        lhs = finish(binary);
    }
}

/** cast := ( type-name ) cast | ( type-name ) { initializers } postfix* | unary */
Expr *Parser::parse_cast() {
    if (!at_parenthesized_type()) {
        return parse_unary();
    }

    const Nested level(_depth, _depth + 1);
    Loc loc = advance().loc;
    Type *type = parse_type_name(true);

    // `(int, Error) f(void);` at block scope reads as a cast up to the `,` (spec 6.2).
    if (at(",")) {
        fail_here(std::string(RETURN_LIST_PLACEMENT));
    }

    mark(_pos, TokenRole::CastClose);
    expect(")", "after the type name");

    if (at("{")) {
        return parse_compound_literal(type, loc);
    }

    Expr *cast = _ast.make<Expr>(ExprKind::Cast, loc);
    cast->type = type;
    cast->lhs = parse_cast();

    if (type->kind == TypeKind::Builtin && type->builtin == BuiltinKind::Void) {
        throw_away(cast->lhs);
    }

    return finish(cast);
}

Expr *Parser::parse_compound_literal(Type *type, const Loc &loc) {
    mark(_pos - 1, TokenRole::CastClose);  // the `)` of the type, which the `{` follows
    Expr *literal = _ast.make<Expr>(ExprKind::CompoundLiteral, loc);
    literal->type = type;
    literal->init = parse_initializer_list();

    return parse_postfix_tail(finish(literal));
}

Expr *Parser::parse_unary() {
    if (at("++") || at("--") || (peek().kind == TokenKind::Punct && contains(PREFIX_OPERATORS, peek().text))) {
        const Nested level(_depth, _depth + 1);
        mark(_pos, TokenRole::Prefix);
        const Token &op = advance();
        Expr *expr = _ast.make<Expr>(ExprKind::Unary, op.loc);
        expr->op = op.text;

        // A cast is a value, so that `++(int)x`, which C's grammar has not, is the checker's error (C23 6.5.4).
        expr->lhs = parse_cast();
        expr->lhs->any_chain_value = expr->op == "&";

        return finish(expr);
    }

    if (at("sizeof")) {
        return parse_sizeof();
    }

    if (at("alignof")) {
        return parse_alignof();
    }

    if (at("&&")) {
        fail_here("the address of a label is GCC's, not Cove's, and has no Cove form (spec 7.1)");
    }

    return parse_postfix_tail(parse_primary());
}

/** sizeof unary | sizeof ( type-name ) | sizeof ( type-name ) { ... } */
Expr *Parser::parse_sizeof() {
    const Nested level(_depth, _depth + 1);
    Expr *expr = _ast.make<Expr>(ExprKind::SizeofExpr, advance().loc);

    if (!at_parenthesized_type()) {
        expr->lhs = parse_unary();

        return finish(expr);
    }

    Loc paren_loc = advance().loc;
    Type *type = parse_type_name(true);
    expect(")", "after the type name");

    if (at("{")) {
        expr->lhs = parse_compound_literal(type, paren_loc);
    } else {
        expr->kind = ExprKind::SizeofType;
        expr->type = type;
    }

    return finish(expr);
}

Expr *Parser::parse_alignof() {
    Expr *expr = _ast.make<Expr>(ExprKind::AlignofType, advance().loc);
    expect("(", "after alignof");

    // A lone name no scope declares is a type only the C compiler or resolution can tell, as `_Float16`.
    auto scoped = [this](const auto &scope) { return scope.contains(std::string(peek().text)); };
    bool lone = at_identifier() && at(")", path_length(0)) && std::ranges::none_of(_scopes, scoped);

    if (!at_type_name_start(0) && !lone) {
        fail_here("'alignof' takes a type in C23: write 'alignof(typeof(x))' (spec 7.1)");
    }

    expr->type = parse_type_name(true);
    expect(")", "after the type name");

    return finish(expr);
}

/** Apply postfix operators, for `call_only` up to a call: indexing, calls, member access, increment and decrement. */
Expr *Parser::parse_postfix_tail(Expr *expr, bool call_only) {
    Expr *first_test = nullptr;  // the chain's first `?.` member, while a chain is open
    const Nested nested(_depth, _depth);

    for (; !call_only || expr->kind != ExprKind::Call; _depth++) {
        Loc loc = peek().loc;

        if (accept("[")) {
            Expr *index = _ast.make<Expr>(ExprKind::Index, loc);
            index->lhs = expr;
            index->rhs = at(":") ? nullptr : parse_expression();

            if (accept(":")) {
                mark(_pos - 1, TokenRole::Tight);
                index->op = ":";
                index->cond = at("]") ? nullptr : parse_expression();
            }

            expect("]", "to close the subscript");
            expr = finish(index);
        } else if (accept("(")) {
            Expr *call = _ast.make<Expr>(ExprKind::Call, loc);
            call->lhs = expr;

            // A function-like macro's arguments are the C preprocessor's (spec 2.4).
            const std::vector<Ident> &path = expr->name.segments;
            bool named = expr->kind == ExprKind::Name && path.size() <= 2;
            const CName *macro =
                named ? _oracle.function_macro(path.size() == 2 ? path[0].name : "", path.back().name) : nullptr;
            std::optional<std::vector<MacroPiece>> pieces = macro != nullptr ? macro_pieces(*macro) : std::nullopt;

            if (pieces) {
                parse_macro_arguments(call, *macro, *pieces);
            }

            // libclang also knows how clang's builtins use a name that may be a type's (assign_untold_roles).
            std::string builtin = named && path.back().name.starts_with("__builtin_") ? path.back().name : "";
            std::vector<std::string> written = builtin.empty() || pieces ? std::vector<std::string>{} : piece_texts();

            _open_calls++;

            while (!pieces && !at(")")) {
                size_t at_piece = call->args.size();
                bool untold = at_piece < written.size() && at_identifier() && at_type_name_start(0);
                MacroRole role = untold ? _oracle.macro_roles(builtin, written)[at_piece] : MacroRole{};

                // Positional arguments come first; `.name = value` names its parameter (spec 7.16).
                if (!call->called->arg_names.empty() && !at(".")) {
                    fail_here("a positional argument cannot follow a named one; name it, or move it before them (spec "
                              "7.16)");
                }

                // `...e` forwards the va_list e, and ends the list (spec 7.6).
                call->forwards_va = accept("...");

                if (call->forwards_va || !at(".") || parse_argument_name(call)) {
                    call->args.push_back(call->forwards_va ? parse_assignment() : parse_call_argument(role));
                }

                if (call->forwards_va || !at(",")) {
                    break;
                }

                call->called.edit().commas.push_back(advance().loc);

                if (at(")")) {
                    report_unfinished("an argument after ','");
                }
            }

            _open_calls--;
            call->called.edit().close = peek().loc;

            // A list still being typed ends at the `;`, so that its call and its body keep their nodes.
            if (at(";")) {
                report_unfinished("')' to close the argument list");
            } else {
                expect(")", "to close the argument list");
            }

            expr = finish(call);
        } else if (at(".") || at("->") || at("?.")) {
            // `?.` is a `.` member marked null_safe (spec 4.4).
            Expr *member = _ast.make<Expr>(ExprKind::Member, loc);
            member->null_safe = at("?.");

            if (member->null_safe && !_in_body) {
                fail_here(std::string(NULL_SAFE_PLACEMENT));
            }

            const Token &op = advance();
            member->op = member->null_safe ? "." : op.text;
            member->access.edit().op_loc = op.loc;
            member->lhs = expr;

            // A member name not yet typed: an empty name at the operator, which no stage looks up.
            if (at_identifier()) {
                member->access.edit().member = expect_identifier("a member name");
            } else {
                report_missing("a member name");
                end_line_at_missing();
                member->access.edit().member = Ident{"", op.loc};
            }

            if (member->op == "." && at_call_type_args()) {
                member->name.type_args = parse_type_args();
            }

            expr = finish(member);
            first_test = first_test == nullptr && member->null_safe ? member : first_test;
        } else if (at("++") || at("--")) {
            expr = end_chain(expr, first_test);  // `++` and `--` apply to the chain's value
            Expr *post = _ast.make<Expr>(ExprKind::PostIncDec, loc);
            post->op = advance().text;
            post->lhs = expr;
            expr = finish(post);
        } else {
            return end_chain(expr, first_test);
        }
    }

    return expr;
}

/**
 * End an open chain: wrap `expr` in a Chain node at the chain's first `?.` and forget that `?.`, so what follows
 * applies to the chain's value (spec 4.4). With no chain open, `expr` is returned as it is.
 */
Expr *Parser::end_chain(Expr *expr, Expr *&first_test) {
    if (first_test == nullptr) {
        return expr;
    }

    Expr *chain = _ast.make<Expr>(ExprKind::Chain, first_test->loc);
    chain->lhs = expr;
    first_test = nullptr;

    return finish(chain);
}

/**
 * Mark `expr` as a value thrown away, where a chain may give any value (spec 4.4), and through parentheses and commas
 * the operand that gives it, as must-use counts them (spec 6.1).
 */
void Parser::throw_away(Expr *expr) {
    expr->any_chain_value = true;

    if (expr->kind == ExprKind::Paren || expr->kind == ExprKind::Comma) {
        throw_away(expr->kind == ExprKind::Paren ? expr->lhs : expr->rhs);
    }
}

/**
 * A call argument: an expression, or a type name, which only a macro such as `va_arg` accepts (spec 2.4). By the `role`
 * of a member designator, a name is the member's, also where it is a type's too, as `size` in `offsetof(Box, size)`.
 */
Expr *Parser::parse_call_argument(MacroRole role) {
    if (!at_type_name_start(0) || (role.kind == MacroRole::Member && at_identifier())) {
        return parse_assignment();
    }

    Expr *arg = _ast.make<Expr>(ExprKind::TypeArg, peek().loc);
    arg->type = parse_type_name(false);

    return finish(arg);
}

/**
 * Read a named argument's `.name =` into `call` (spec 7.16), and return true when its value follows. One not finished,
 * with no name or no `=` before `)` or `,`, as while it is typed, is reported and kept with an empty MacroTokens value,
 * for completion, and it returns false.
 */
bool Parser::parse_argument_name(Expr *call) {
    Loc dot = advance().loc;
    auto unfinished = [this] { return at(")") || at(","); };
    Ident name = unfinished() ? Ident{"", dot} : expect_identifier("a parameter's name");
    call->called.edit().arg_names.push_back(ArgName{dot, name, !unfinished(), nullptr, {}, nullptr, {}});

    if (call->called->arg_names.back().finished) {
        expect("=", "after the parameter's name");

        return true;
    }

    report_missing(name.name.empty() ? "a parameter's name" : "'=' after the parameter's name");
    call->args.push_back(finish(_ast.make<Expr>(ExprKind::MacroTokens, peek().loc)));

    return false;
}

/**
 * The token ranges `ahead` tokens on, just after a `(`, to its matching `)`, split as the C preprocessor splits a macro
 * call's arguments (C23 6.10.5): at each `,` outside nested parentheses, brackets and braces counting for nothing; `()`
 * gives one empty piece. Null when the parentheses do not close.
 */
std::optional<std::vector<MacroPiece>> Parser::comma_pieces(size_t ahead) const {
    std::vector<MacroPiece> pieces;
    size_t begin = _pos + ahead;
    int depth = 0;

    for (size_t i = begin; i < _tokens.size() && _tokens[i].kind != TokenKind::Eof; i++) {
        bool last = depth == 0 && _tokens[i].is(")");

        if (last || (depth == 0 && _tokens[i].is(","))) {
            pieces.push_back({begin, i});
            begin = i + 1;
        }

        if (last) {
            return pieces;
        }

        depth += static_cast<int>(_tokens[i].is("(")) - static_cast<int>(_tokens[i].is(")"));
    }

    return std::nullopt;
}

/** The text of each piece of the arguments of the call whose `(` was just read; none where its parentheses stay open. */
std::vector<std::string> Parser::piece_texts() const {
    std::vector<std::string> texts;

    for (const MacroPiece &piece : comma_pieces().value_or(std::vector<MacroPiece>{})) {
        texts.push_back(tokens_text(piece.begin, piece.end));
    }

    return texts;
}

/**
 * The arguments of the call of `macro` whose `(` was just read (comma_pieces). A macro without parameters called as
 * `F()` gets none, any other `()` one empty argument. Null when the parentheses do not close.
 */
std::optional<std::vector<MacroPiece>> Parser::macro_pieces(const CName &macro) const {
    std::optional<std::vector<MacroPiece>> pieces = comma_pieces();
    bool none = pieces && macro.params == 0 && !macro.variadic && pieces->size() == 1 &&
                pieces->front().begin == pieces->front().end;

    return none ? std::vector<MacroPiece>{} : pieces;
}

/**
 * Parse the arguments of `call`, a call of `macro`, from its `pieces` (macro_pieces), each by how the expansion uses
 * it (TypeOracle::macro_roles), and mark the call preprocessor_split. A call with the wrong number of pieces, which
 * the checker reports, asks no roles: each piece is kept as written. An argument that Cove's grammar continues past a
 * `,`, as a compound literal, spans several pieces: it has their role when they share one, else it is a value, with a
 * warning that the macro uses the pieces apart (spec 2.4).
 */
void Parser::parse_macro_arguments(Expr *call, const CName &macro, const std::vector<MacroPiece> &pieces) {
    const std::vector<Ident> &path = call->lhs->name.segments;
    std::vector<std::string> texts;

    for (const MacroPiece &piece : pieces) {
        texts.push_back(tokens_text(piece.begin, piece.end));
    }

    // A call whose definition in effect Cove cannot tell is kept as written (CName::shape_unknown).
    bool counted = !macro.shape_unknown && (macro.variadic ? pieces.size() >= macro.params : pieces.size() == macro.params);
    std::vector<MacroRole> roles = counted ? _oracle.macro_roles(path.back().name, texts)
                                           : std::vector<MacroRole>(pieces.size(), MacroRole{MacroRole::Other});
    call->preprocessor_split = true;

    // The checker reports any other count, but a body after the call would be an error of its own first (spec 2.4).
    if (!counted && !macro.shape_unknown && !pieces.empty() && at("{", pieces.back().end + 1 - _pos)) {
        fatal(call->lhs->loc, "wrong number of arguments for '" + path.back().name + "': " +
                                  (macro.variadic ? "at least " : "") + std::to_string(macro.params) + " expected, " +
                                  std::to_string(pieces.size()) + " given");
    }

    for (size_t j = 0; j < pieces.size();) {
        bool as_written = roles.at(j).perhaps && (_trial || !parses_as(pieces, j, roles[j]));
        roles[j] = as_written ? MacroRole{MacroRole::Other} : roles[j];
        Expr *arg = parse_macro_argument(pieces[j], roles.at(j));
        auto spanned = std::ranges::find(pieces.begin() + static_cast<std::ptrdiff_t>(j), pieces.end(), _pos,
                                         &MacroPiece::end);

        if (spanned == pieces.end()) {
            fail_here("expected ',' or ')' after this argument of '" + path.back().name + "'");
        }

        auto k = static_cast<size_t>(spanned - pieces.begin());
        bool shared = std::all_of(roles.begin() + static_cast<std::ptrdiff_t>(j),
                                  roles.begin() + static_cast<std::ptrdiff_t>(k) + 1,
                                  [&](const MacroRole &role) { return role == roles[j]; });

        if (!shared) {
            warning(_tokens[pieces[j].end].loc, "the C preprocessor splits this argument of '" + path.back().name +
                                                     "' here, into " + std::to_string(k - j + 1) + " arguments that '" +
                                                     path.back().name + "' uses in different ways; Cove checks it " +
                                                     "as one expression (spec 2.4)");
        }

        arg->macro_role = shared ? roles[j] : MacroRole{};
        arg->macro_span = static_cast<uint8_t>(k - j + 1);
        arg->rare.edit().macro_arg_text = tokens_text(pieces[j].begin, _pos);
        call->args.push_back(arg);
        j = k + 1;
        _pos += j < pieces.size() ? 1 : 0;  // the `,` before the next piece
    }
}

/**
 * True if the argument at the cursor, from the piece `j` of `pieces` on, parses by `role`, and up to a piece's end:
 * tried in a copy of the parser, with its diagnostics, nodes, type words and attribute arguments dropped, as the parse
 * that is kept gives them again.
 */
bool Parser::parses_as(const std::vector<MacroPiece> &pieces, size_t j, MacroRole role) const {
    Parser trial(*this);
    trial._trial = true;
    std::vector<Diagnostic> found;
    Ast::NodeCounts nodes = _ast.node_counts();
    size_t words = _type_words.size();
    size_t attributes = _attribute_arguments.size();

    try {
        DiagnosticScope scope(found, peek().loc, _tokens.back().loc);
        trial.parse_macro_argument(pieces[j], role);
    } catch (const FatalError &) {
        // Its error is in `found`.
    }

    _ast.drop_nodes_after(nodes);
    _type_words.resize(words);
    _attribute_arguments.resize(attributes);

    // The parser goes on past some errors, as a struct defined in a type name.
    return std::ranges::find(found, Severity::Error, &Diagnostic::severity) == found.end() &&
           std::ranges::find(pieces, trial._pos, &MacroPiece::end) != pieces.end();
}

/**
 * One argument of a macro call from its first `piece`, by its `role`: an empty one, or one C looks nothing up in, as
 * its tokens (ExprKind::MacroTokens), not parsed; a type where only a type may stand, an unknown name included, else
 * an expression or a type name (parse_call_argument).
 */
Expr *Parser::parse_macro_argument(const MacroPiece &piece, MacroRole role) {
    if (piece.begin == piece.end || role.kind == MacroRole::Other) {
        Expr *arg = _ast.make<Expr>(ExprKind::MacroTokens, peek().loc);
        mark_verbatim(piece.begin, piece.end);
        _pos = piece.end;

        return finish(arg);
    }

    if (role.kind == MacroRole::Type && at_identifier()) {
        Expr *arg = _ast.make<Expr>(ExprKind::TypeArg, peek().loc);
        arg->type = parse_type_name(true);

        return finish(arg);
    }

    return parse_call_argument(role);
}

Expr *Parser::parse_primary() {
    const Token &tok = peek();
    reject_unsupported_keyword();

    if (tok.is("(") && at("{", 1)) {
        fail_here("a statement expression '({ … })' is GCC's, not Cove's: use an 'inline' function or a generic "
                  "(spec 7.1)");
    }

    if (tok.is("(")) {
        Expr *paren = _ast.make<Expr>(ExprKind::Paren, advance().loc);
        paren->lhs = parse_expression();
        expect(")", "to close the parenthesized expression");

        return finish(paren);
    }

    if (tok.kind == TokenKind::Number) {
        return parse_number();
    }

    if (tok.kind == TokenKind::StringLiteral ||
        (tok.kind == TokenKind::Identifier && peek(1).kind == TokenKind::StringLiteral)) {
        return parse_string();
    }

    if (tok.kind == TokenKind::CharLiteral || tok.is("true") || tok.is("false") || tok.is("nullptr")) {
        ExprKind kind = tok.kind == TokenKind::CharLiteral ? ExprKind::CharLiteral
                        : tok.is("nullptr")                ? ExprKind::NullptrLiteral
                                                           : ExprKind::BoolLiteral;
        Expr *literal = _ast.make<Expr>(kind, tok.loc);
        literal->text = advance().text;

        return finish(literal);
    }

    if (tok.is("self")) {
        return parse_self();
    }

    // `Self::new()` names an impl function of the impl's struct (spec 3.1, 3.4); a lone `Self` is a type, not a value.
    // `Stack<int>::new` names one of a generic struct's, the struct's type arguments before `::` (spec 8.6).
    if (tok.kind == TokenKind::Identifier || (tok.is("Self") && !at_self_type(0))) {
        Expr *name = _ast.make<Expr>(ExprKind::Name, tok.loc);
        bool generic = at_generic_name(0);
        bool generic_head = at_generic_head(0);
        name->name = parse_name_path();

        if (generic_head) {
            name->name.rare.edit().head_type_args = parse_type_args();
            continue_name_path(name->name);  // at_generic_head saw `::` after the arguments
        }

        if ((generic && at("<")) || (name->name.is_qualified() && at_call_type_args(_in_test_file))) {
            name->name.type_args = parse_type_args();
        }

        return finish(name);
    }

    // An operand of a call's argument not typed yet: empty tokens, of unknown type, and parsing goes on. Only there
    // does a caller consume the token or stop at it.
    if (_open_calls > 0 && (at(")") || at(",") || at("]") || at(";"))) {
        report_unfinished("an expression");

        return finish(_ast.make<Expr>(ExprKind::MacroTokens, tok.loc));
    }

    fail_here("expected an expression, found " +
              std::string(tok.kind == TokenKind::Eof ? "end of file" : "'" + std::string(tok.text) + "'"));
}

Expr *Parser::parse_number() {
    const Token &tok = advance();
    bool separated = tok.text.find('\'') != std::string_view::npos;
    std::string_view text = separated ? _ast.keep_text(strip_digit_separators(tok.text)) : tok.text;
    ExprKind kind = is_floating_constant(text) ? ExprKind::FloatLiteral : ExprKind::IntLiteral;
    Expr *literal = _ast.make<Expr>(kind, tok.loc);
    literal->text = text;

    return finish(literal);
}

/**
 * A string literal: one token, or a concatenation whose pieces `args` holds in order, adjacent literals and names next
 * to them. An identifier directly before a literal, or after one on the same line, is a piece, a name that resolution
 * binds and the checker reads, such as `PRId64` (spec 2.4). The line rule leaves a missing `;` after a line's last
 * literal to the parser's own error.
 */
Expr *Parser::parse_string() {
    std::vector<Expr *> pieces;
    const Token *last = nullptr;  // the previous piece's token if it is a literal, else null

    while (peek().kind == TokenKind::StringLiteral ||
           (at_identifier() && ((last != nullptr && !on_later_line(peek().loc, last->loc)) ||
                                peek(1).kind == TokenKind::StringLiteral))) {
        const Token &tok = advance();
        last = tok.kind == TokenKind::StringLiteral ? &tok : nullptr;
        Expr *piece = _ast.make<Expr>(last != nullptr ? ExprKind::StringLiteral : ExprKind::Name, tok.loc);

        if (last != nullptr) {
            piece->text = tok.text;
        } else {
            piece->name.segments.push_back(Ident{std::string(tok.text), tok.loc});
        }

        pieces.push_back(finish(piece));
    }

    if (pieces.size() == 1 && pieces[0]->kind == ExprKind::StringLiteral) {
        return pieces[0];
    }

    // None when no literal stands here, which parse_static_assert reports.
    Expr *literal = _ast.make<Expr>(ExprKind::StringLiteral, pieces.empty() ? peek().loc : pieces[0]->loc);
    literal->args = std::move(pieces);

    return finish(literal);
}

/** Parse `self` (spec 3.1): a name for the method's generated first parameter. */
Expr *Parser::parse_self() {
    const Token &tok = peek();

    if (_self_scope == SelfScope::StaticBody) {
        fatal(tok.loc, "'self' cannot be used in a static function (spec 3.1)");
    }

    if (_self_scope != SelfScope::MethodBody) {
        fatal(tok.loc, "'self' can only be used inside a method (spec 3.1)");
    }

    Expr *name = _ast.make<Expr>(ExprKind::Name, tok.loc);
    name->name.segments.push_back(Ident{"self", advance().loc});

    return finish(name);
}

} // namespace cove
