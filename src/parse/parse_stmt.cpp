#include "parse/parser_internal.h"

namespace cove {

/** Parse a declaration, preprocessor line or statement inside a block. */
Stmt *Parser::parse_block_item() {
    Loc loc = peek().loc;

    if (peek().kind == TokenKind::Directive) {
        Stmt *stmt = _ast.new_stmt(StmtKind::Decl, loc);
        stmt->decl = parse_directive();

        return stmt;
    }

    bool force_type_name = false;

    if (at_declaration_start(force_type_name)) {
        Stmt *stmt = _ast.new_stmt(StmtKind::Decl, loc);
        stmt->decl = parse_declaration(DeclContext::Block, force_type_name);

        return stmt;
    }

    return parse_statement();
}

Stmt *Parser::parse_statement() {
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
        return parse_while();
    }

    if (at("do")) {
        return parse_do_while();
    }

    if (at("for")) {
        return parse_for();
    }

    if (at("switch")) {
        return parse_switch();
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
        return _ast.new_stmt(StmtKind::Null, advance().loc);
    }

    if (at_identifier() && at(":", 1)) {
        return parse_label();
    }

    return parse_expression_statement();
}

Stmt *Parser::parse_compound() {
    Stmt *stmt = _ast.new_stmt(StmtKind::Compound, expect("{", "").loc);
    push_scope();

    while (!at("}")) {
        if (peek().kind == TokenKind::Eof) {
            fail(stmt->loc, "block is never closed");
        }

        stmt->items.push_back(parse_block_item());
    }

    stmt->end_loc = advance().loc;
    pop_scope();

    return stmt;
}

Expr *Parser::parse_parenthesized_condition() {
    expect("(", "before the condition");
    Expr *cond = parse_expression();
    expect(")", "after the condition");

    return cond;
}

Stmt *Parser::parse_if() {
    Stmt *stmt = _ast.new_stmt(StmtKind::If, advance().loc);
    stmt->expr = parse_parenthesized_condition();
    stmt->body = parse_statement();

    if (accept("else")) {
        stmt->else_body = parse_statement();
    }

    return stmt;
}

Stmt *Parser::parse_while() {
    Stmt *stmt = _ast.new_stmt(StmtKind::While, advance().loc);
    stmt->expr = parse_parenthesized_condition();
    stmt->body = parse_statement();

    return stmt;
}

Stmt *Parser::parse_do_while() {
    Stmt *stmt = _ast.new_stmt(StmtKind::DoWhile, advance().loc);
    stmt->body = parse_statement();
    expect("while", "after the do-while body");
    stmt->expr = parse_parenthesized_condition();
    expect(";", "after do-while");

    return stmt;
}

/** Parse `for (init; cond; inc) body`. The init clause may be a declaration, scoped to the loop. */
Stmt *Parser::parse_for() {
    Stmt *stmt = _ast.new_stmt(StmtKind::For, advance().loc);
    expect("(", "after 'for'");
    push_scope();

    bool force_type_name = false;

    if (at_declaration_start(force_type_name)) {
        stmt->init = _ast.new_stmt(StmtKind::Decl, peek().loc);
        stmt->init->decl = parse_declaration(DeclContext::ForInit, force_type_name);
    } else if (!accept(";")) {
        stmt->init = parse_expression_statement();
    }

    if (!at(";")) {
        stmt->expr = parse_expression();
    }

    expect(";", "after the loop condition");

    if (!at(")")) {
        stmt->inc = parse_expression();
    }

    expect(")", "to close the for clauses");
    stmt->body = parse_statement();
    pop_scope();

    return stmt;
}

Stmt *Parser::parse_switch() {
    Stmt *stmt = _ast.new_stmt(StmtKind::Switch, advance().loc);
    stmt->expr = parse_parenthesized_condition();
    stmt->body = parse_statement();

    return stmt;
}

Stmt *Parser::parse_case() {
    Stmt *stmt = _ast.new_stmt(StmtKind::Case, advance().loc);
    stmt->expr = parse_conditional();
    expect(":", "after the case value");
    stmt->body = parse_labeled_body();

    return stmt;
}

Stmt *Parser::parse_default() {
    Stmt *stmt = _ast.new_stmt(StmtKind::Default, advance().loc);
    expect(":", "after 'default'");
    stmt->body = parse_labeled_body();

    return stmt;
}

Stmt *Parser::parse_jump() {
    const Token &keyword = advance();
    Stmt *stmt = nullptr;

    if (keyword.is("break")) {
        stmt = _ast.new_stmt(StmtKind::Break, keyword.loc);
    } else if (keyword.is("continue")) {
        stmt = _ast.new_stmt(StmtKind::Continue, keyword.loc);
    } else if (keyword.is("goto")) {
        stmt = _ast.new_stmt(StmtKind::Goto, keyword.loc);
        stmt->label = expect_identifier("a label name");
    } else {
        stmt = _ast.new_stmt(StmtKind::Return, keyword.loc);

        if (!at(";")) {
            stmt->expr = parse_expression();
        }
    }

    expect(";", "after '" + std::string(keyword.text) + "'");

    return stmt;
}

Stmt *Parser::parse_label() {
    Stmt *stmt = _ast.new_stmt(StmtKind::Label, peek().loc);
    stmt->label = expect_identifier("a label name");
    advance();
    stmt->body = parse_labeled_body();

    return stmt;
}

/** The statement after a label. C23 allows a label before a declaration or at the end of a block (null body). */
Stmt *Parser::parse_labeled_body() {
    if (at("}")) {
        return nullptr;
    }

    return parse_block_item();
}

Stmt *Parser::parse_expression_statement() {
    Stmt *stmt = _ast.new_stmt(StmtKind::Expr, peek().loc);
    stmt->expr = parse_expression();
    expect(";", "after expression");

    return stmt;
}

} // namespace cove
