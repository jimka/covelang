// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <algorithm>

#include "parse/parser_internal.h"

namespace cove {

/** The one message for an element that is more than a type and a name, or a discard with attributes (spec 6.3). */
static constexpr const char *ELEMENT_EXTRAS =
    "an element of a destructuring declaration is a type and a name only, without storage class, attributes or "
    "alignment (spec 6.3)";

/** Take `[[inline]]` out of `attrs`, a declaration's, since there it marks the statement (spec 7.5). */
static Attributes take_inline(RareAttributes &attrs) {
    const Attribute *found = find_attribute(attrs, "inline");

    if (found == nullptr) {
        return {};
    }

    Attributes taken{*found};
    std::erase_if(attrs.edit(), [](const Attribute &attr) { return attr.spelling == "inline"; });

    return taken;
}

/** Parse a declaration, preprocessor line or statement inside a block. */
Stmt *Parser::parse_block_item() {
    Loc loc = peek().loc;
    const Nested start(_statement_start, _pos);

    if (peek().kind == TokenKind::Directive) {
        Stmt *stmt = _ast.make<Stmt>(StmtKind::Decl, loc);
        stmt->decl = parse_directive(true);

        return stmt;
    }

    if (at_discard_before_declaration()) {
        RareAttributes attrs;
        attrs = parse_attributes();
        Attributes inline_attrs = take_inline(attrs);

        if (!attrs.empty()) {
            fatal(loc, ELEMENT_EXTRAS);
        }

        Stmt *stmt = parse_destructuring_declaration(loc, nullptr);
        stmt->attrs = std::move(inline_attrs);

        return stmt;
    }

    bool force_type_name = false;

    if (at_declaration_start(force_type_name)) {
        DeclGroup *group = parse_declaration(DeclContext::Block, force_type_name);

        Attributes inline_attrs = take_inline(group->attrs);

        // parse_one_declarator leaves a `,` only before another destructuring element (spec 6.3).
        Stmt *stmt = nullptr;

        if (at(",")) {
            stmt = parse_destructuring_declaration(loc, group);
        } else {
            stmt = _ast.make<Stmt>(StmtKind::Decl, loc);
            stmt->decl = group;
        }

        stmt->attrs = std::move(inline_attrs);

        return stmt;
    }

    return parse_statement();
}

/** True for the identifier `_` `ahead` tokens on, which discards a value in a destructuring (spec 6.3). */
bool Parser::at_discard(size_t ahead) const {
    return at_identifier(ahead) && peek(ahead).text == "_";
}

/** True if the element `ahead` tokens on can continue a destructuring declaration: `_` before `,` or `=`, or a type. */
bool Parser::at_destructuring_element(size_t ahead) const {
    bool force_type_name = false;

    return (at_discard(ahead) && (at(",", ahead + 1) || at("=", ahead + 1))) ||
           at_declaration_start(force_type_name, ahead);
}

/**
 * True for `_, _, … T name`, after any attributes: discards followed by a declaration start a destructuring declaration
 * (spec 6.3), while `_, b = f();` stays an expression statement, the destructuring assignment.
 */
bool Parser::at_discard_before_declaration() const {
    size_t first = skip_attribute_tokens(0);
    size_t ahead = first;

    while (at_discard(ahead) && at(",", ahead + 1)) {
        ahead += 2;
    }

    bool force_type_name = false;

    return ahead > first && at_declaration_start(force_type_name, ahead);
}

/**
 * Parse a destructuring declaration (spec 6.3) from its first element on.
 *
 * @param first - the first element, already parsed, with the cursor at the `,` after it; null when the statement
 * starts with `_`, with the cursor at that `_`.
 */
Stmt *Parser::parse_destructuring_declaration(const Loc &loc, DeclGroup *first) {
    Stmt *stmt = _ast.make<Stmt>(StmtKind::Destructure, loc);

    if (first != nullptr) {
        add_destructuring_element(stmt, first);
    } else {
        parse_destructuring_element(stmt);
    }

    while (stmt->expr == nullptr) {
        expect(",", "between the elements of a destructuring declaration");
        parse_destructuring_element(stmt);
    }

    return stmt;
}

/** Parse one element: `_`, possibly followed by `= call;`, or a type and a name. */
void Parser::parse_destructuring_element(Stmt *stmt) {
    if (at_discard(0) && (at(",", 1) || at("=", 1))) {
        advance();
        stmt->elements.push_back(nullptr);

        if (accept("=")) {
            stmt->expr = parse_assignment();
            expect_semicolon("after the destructuring declaration");
        }

        return;
    }

    bool force_type_name = false;

    if (!at_declaration_start(force_type_name)) {
        fail_here("expected a type and a name, or '_', in a destructuring declaration (spec 6.3)");
    }

    add_destructuring_element(stmt, parse_declaration(DeclContext::Block, force_type_name));
}

/**
 * Add a typed element. parse_one_declarator consumed the `;` unless a `,` follows, so without a `,` this is the last
 * element and its initializer is the call (spec 6.3).
 */
void Parser::add_destructuring_element(Stmt *stmt, DeclGroup *element) {
    check_destructuring_element(*element);
    stmt->elements.push_back(element);
    Decl *decl = element->decl;

    if (at(",")) {
        if (decl->init != nullptr) {
            fatal(decl->init->loc, "only the last element of a destructuring declaration is followed by '=' and the "
                                  "call (spec 6.3)");
        }

        return;
    }

    if (decl->init == nullptr) {
        fatal(decl->name.loc, "a destructuring declaration ends with '=' and a call, as in 'int n, Error e = parse(s);' "
                             "(spec 6.3)");
    }

    if (decl->init->is_list) {
        fatal(decl->init->loc, "the value of a destructuring declaration is a call, not a brace list (spec 6.3)");
    }

    stmt->expr = decl->init->expr;
    decl->init = nullptr;
}

/** Reject an element that is more than a type and a name (spec 6.3). */
void Parser::check_destructuring_element(const DeclGroup &element) const {
    if (element.decl == nullptr) {
        fatal(element.loc, "expected a type and a name, or '_', in a destructuring declaration (spec 6.3)");
    }

    const Decl &decl = *element.decl;

    if (decl.type->kind == TypeKind::Function) {
        fatal(decl.name.loc, "an element of a destructuring declaration declares a variable, not a function (spec 6.3)");
    }

    bool has_extras = element.storage != 0 || element.is_inline ||
                      element.align_type != nullptr || element.align_expr != nullptr || !element.attrs.empty() ||
                      !decl.attrs.empty();

    if (has_extras) {
        fatal(element.loc, ELEMENT_EXTRAS);
    }
}

Stmt *Parser::parse_statement() {
    const Nested level(_depth, _depth + 1);
    const Nested start(_statement_start, _pos);
    mark_item(_pos);
    Attributes attrs = parse_attributes();
    Stmt *stmt = parse_unlabeled_statement();
    stmt->attrs = std::move(attrs);

    return stmt;
}

Stmt *Parser::parse_unlabeled_statement() {
    reject_unsupported_keyword();

    if (at("{")) {
        return parse_compound();
    }

    if (at("if")) {
        return parse_if();
    }

    if (at("while")) {
        return parse_while_or_switch(StmtKind::While);
    }

    if (at("do")) {
        return parse_do_while();
    }

    if (at("for")) {
        return parse_for();
    }

    if (at("switch")) {
        return parse_while_or_switch(StmtKind::Switch);
    }

    if (at("case")) {
        return parse_case();
    }

    if (at("default")) {
        return parse_default();
    }

    if (at("break") || at("continue") || at("goto") || at("return")) {
        return parse_jump();
    }

    if (at(";")) {
        return _ast.make<Stmt>(StmtKind::Null, advance().loc);
    }

    if (at_identifier() && at(":", 1)) {
        return parse_label();
    }

    return parse_expression_statement();
}

Stmt *Parser::parse_compound() {
    mark(_pos, TokenRole::Block);
    Stmt *stmt = _ast.make<Stmt>(StmtKind::Compound, expect("{", "").loc);
    push_scope();

    while (!at("}")) {
        if (peek().kind == TokenKind::Eof) {
            fatal(stmt->loc, "block is never closed");
        }

        mark_item(_pos);
        stmt->items.push_back(at("defer") ? parse_defer() : parse_block_item());
    }

    stmt->end_loc = advance().loc;
    pop_scope();

    return stmt;
}

/** Parse `defer statement` (spec 7.12). parse_compound calls it, so a `defer` is always a block item. */
Stmt *Parser::parse_defer() {
    Stmt *stmt = _ast.make<Stmt>(StmtKind::Defer, advance().loc);
    bool force_type_name = false;

    if (at_discard_before_declaration() || at_declaration_start(force_type_name)) {
        fatal(peek().loc, "'defer' takes a statement, not a declaration (spec 7.12)");
    }

    stmt->body = parse_statement();

    return stmt;
}

Expr *Parser::parse_parenthesized_condition() {
    expect("(", "before the condition");
    Expr *cond = parse_expression();
    expect(")", "after the condition");

    return cond;
}

/**
 * Parse the body of `if`, `else`, `for`, `while` or `do`, of the `kind` cove fmt gives it braces of when it has none:
 * its first token is marked with `kind`, and its last counts one more body ending there (TokenMark).
 */
Stmt *Parser::parse_body(BodyStart kind) {
    size_t first = _pos;
    bool braced = at("{");
    push_scope();  // a block of its own (C23 6.8.5)
    Stmt *body = parse_statement();
    pop_scope();

    if (!braced && first < _marks.size()) {
        // Braces around a body with a conditional line between its head and its end would close in one branch only.
        auto offset = [](const Token &token) { return token.loc.offset; };
        auto after = std::ranges::upper_bound(_skipped, _tokens[first - 1].loc.offset, {}, offset);
        bool split = after != _skipped.end() && after->loc.offset < _tokens[_pos - 1].loc.offset;
        _marks[first].body = split ? BodyStart::Conditional : kind;
        _marks[_pos - 1].braces_after++;
    }

    return body;
}

Stmt *Parser::parse_if() {
    Stmt *stmt = _ast.make<Stmt>(StmtKind::If, advance().loc);
    stmt->expr = parse_parenthesized_condition();
    stmt->body = parse_body(BodyStart::Then);

    // An `if` after `else` takes no braces of its own: `else if` stays a chain.
    if (accept("else")) {
        stmt->else_body = at("if") ? parse_statement() : parse_body(BodyStart::Other);
    }

    return stmt;
}

/** Parse `while (cond) body` or `switch (cond) body`. */
Stmt *Parser::parse_while_or_switch(StmtKind kind) {
    Stmt *stmt = _ast.make<Stmt>(kind, advance().loc);
    stmt->expr = parse_parenthesized_condition();
    stmt->body = kind == StmtKind::While ? parse_body(BodyStart::Other) : parse_statement();

    return stmt;
}

Stmt *Parser::parse_do_while() {
    Stmt *stmt = _ast.make<Stmt>(StmtKind::DoWhile, advance().loc);
    stmt->body = parse_body(BodyStart::Do);
    stmt->end_loc = expect("while", "after the do-while body").loc;
    stmt->expr = parse_parenthesized_condition();
    expect_semicolon("after do-while");

    return stmt;
}

/** Parse `for (init; cond; inc) body`. The init clause may be a declaration, scoped to the loop. */
Stmt *Parser::parse_for() {
    Stmt *stmt = _ast.make<Stmt>(StmtKind::For, advance().loc);
    expect("(", "after 'for'");
    push_scope();

    bool force_type_name = false;

    if (at_declaration_start(force_type_name)) {
        stmt->init = _ast.make<Stmt>(StmtKind::Decl, peek().loc);
        stmt->init->decl = parse_declaration(DeclContext::ForInit, force_type_name);
    } else if (!accept(";")) {
        stmt->init = parse_expression_statement(true);
    }

    if (!at(";")) {
        stmt->expr = parse_expression();
    }

    expect(";", "after the loop condition");

    if (!at(")")) {
        stmt->inc = parse_expression();
        throw_away(stmt->inc);
    }

    expect(")", "to close the for clauses");
    stmt->body = parse_body(BodyStart::Other);
    stmt->end_loc = _tokens[_pos - 1].loc;
    pop_scope();

    return stmt;
}

Stmt *Parser::parse_case() {
    Stmt *stmt = _ast.make<Stmt>(StmtKind::Case, advance().loc);
    stmt->expr = parse_conditional();

    if (at("...")) {
        fail_here("a case range is GCC's, not Cove's: write each 'case', or an 'if' (spec 7.1)");
    }

    expect(":", "after the case value");
    stmt->body = parse_labeled_body();

    return stmt;
}

Stmt *Parser::parse_default() {
    Stmt *stmt = _ast.make<Stmt>(StmtKind::Default, advance().loc);
    expect(":", "after 'default'");
    stmt->body = parse_labeled_body();

    return stmt;
}

Stmt *Parser::parse_jump() {
    const Token &keyword = advance();
    Stmt *stmt = nullptr;

    if (keyword.is("break")) {
        stmt = _ast.make<Stmt>(StmtKind::Break, keyword.loc);
    } else if (keyword.is("continue")) {
        stmt = _ast.make<Stmt>(StmtKind::Continue, keyword.loc);
    } else if (keyword.is("goto")) {
        stmt = _ast.make<Stmt>(StmtKind::Goto, keyword.loc);

        if (at("*")) {
            fail_here("a computed 'goto' is GCC's, not Cove's, and has no Cove form: use a 'switch', or a C header's "
                      "'inline' function (spec 7.1)");
        }

        stmt->rare.edit().label = expect_identifier("a label name");
    } else {
        stmt = _ast.make<Stmt>(StmtKind::Return, keyword.loc);

        if (!at(";")) {
            stmt->expr = parse_expression();
        }
    }

    expect_semicolon("after '" + std::string(keyword.text) + "'");

    return stmt;
}

Stmt *Parser::parse_label() {
    Stmt *stmt = _ast.make<Stmt>(StmtKind::Label, peek().loc);
    stmt->rare.edit().label = expect_identifier("a label name");
    advance();
    stmt->body = parse_labeled_body();

    return stmt;
}

/** The statement after a label. C23 allows a label before a declaration or at the end of a block (null body). */
Stmt *Parser::parse_labeled_body() {
    if (at("}")) {
        return nullptr;
    }

    mark_item(_pos);  // a declaration too, which parse_statement does not mark

    return parse_block_item();
}

/** Parse an expression statement, or, but as the `first_clause` of a `for`, a macro's loop and its body (spec 2.4). */
Stmt *Parser::parse_expression_statement(bool first_clause) {
    Stmt *stmt = _ast.make<Stmt>(StmtKind::Expr, peek().loc);
    const MacroAnswer *macro = macro_answer(0);
    push_scope();
    declare_call_names(macro, std::nullopt);
    bool head = macro != nullptr && !first_clause && macro->heads != MacroAnswer::Heads::None;
    stmt->expr = head ? parse_postfix_tail(parse_primary(), true) : parse_expression();
    pop_scope();
    bool whole = stmt->expr->kind == ExprKind::Call && stmt->expr->lhs->kind == ExprKind::Name;
    stmt->rare.set(&StmtDetails::macro_answer, macro != nullptr && whole && !macro->declares.empty() ? macro : nullptr);
    declare_call_names(stmt->rare->macro_answer, MacroAnswer::Scope::Block);
    throw_away(stmt->expr);

    if (head && macro->heads == MacroAnswer::Heads::Loop && !at(";")) {
        Stmt *loop = _ast.make<Stmt>(StmtKind::For, stmt->loc);
        loop->heads_loop = true;
        loop->init = stmt;
        stmt->rare.edit().macro_answer = macro;
        push_scope();
        declare_call_names(macro, MacroAnswer::Scope::Body);
        loop->body = parse_body(BodyStart::Other);
        loop->end_loc = _tokens[_pos - 1].loc;
        pop_scope();

        return loop;
    }

    if (macro != nullptr && whole && (head ? !at(";") : at("{"))) {
        std::string name = "'" + stmt->expr->lhs->name.segments.back().name + "'";
        fatal(stmt->loc, head ? name + " expands to an 'if' or 'switch' without its statement; only a loop macro takes "
                                       "a body, so write the 'if' or 'switch' in Cove (spec 2.4)"
                              : "libclang reads no loop without its body in this call of " + name +
                                    ", so no '{' may follow it (spec 2.4)");
    }

    expect_semicolon("after expression");

    return stmt;
}

} // namespace cove
