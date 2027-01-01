// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <algorithm>
#include <array>

#include "lex/words.h"
#include "parse/parser_internal.h"
#include "support/diag.h"

namespace cove {

namespace {

/** Keywords that can begin a type name (C23 specifier-qualifier-list). */
constexpr auto TYPE_START_KEYWORDS = std::to_array<std::string_view>({
    "void",          "char",          "short",         "int",           "long",          "float",
    "double",        "signed",        "unsigned",      "bool",          "complex",       "bitint",
    "struct",        "union",         "enum",          "typeof",        "typeof_unqual", "atomic",
    "const",         "volatile",      "restrict",      "alignas",       "__int128",      "int128_t",
    "uint128_t",
});

/** The keywords whose parenthesized operand ends an operand, as a call's arguments do: `sizeof(x)`, `alignof(T)`. */
constexpr auto OPERAND_KEYWORDS = std::to_array<std::string_view>({"sizeof", "alignof"});

/** Keywords that can begin a declaration but not a type name. */
constexpr auto DECLARATION_START_KEYWORDS = std::to_array<std::string_view>({
    "typedef", "extern", "static", "auto", "thread_local", "constexpr", "inline", "static_assert",
});

/** Describe a token for "expected X, found Y" messages. */
std::string describe(const Token &tok) {
    if (tok.kind == TokenKind::Eof) {
        return "end of file";
    }

    if (tok.kind == TokenKind::Directive) {
        return "a preprocessor line";
    }

    return "'" + std::string(tok.text) + "'";
}

/**
 * Pass 2 for one group: parse the body of the function it defines, in `impl` or at file scope (null). A body with a
 * syntax error leaves no node in the Ast: those the error stopped halfway lack the operands their kind promises, and
 * the stages after the parser read every node (Ast::all).
 *
 * @param recover - go on after a body with a syntax error, which then keeps no body, instead of throwing.
 * @returns false if the body had a syntax error, already reported.
 */
bool parse_group_bodies(Module &module, const TypeOracle &oracle, const DeclGroup &group, const ImplDecl *impl,
                        bool recover) {
    if (group.decl == nullptr || !group.decl->has_body) {
        return true;
    }

    Ast::NodeCounts before = module.ast.node_counts();

    // A parser for each body, so that one that stops halfway leaves no scope behind for the next.
    try {
        Parser parser(module, oracle);
        parser.parse_function_body(group.decl, impl);
    } catch (const FatalError &) {
        module.ast.drop_nodes_after(before);

        if (!recover) {
            throw;
        }

        return false;
    }

    return true;
}

} // namespace

bool lex_module(Module &module) {
    // From the end of the import section's last `;`, its export lines' included, so that a comment before the first
    // declaration is recorded too: only blanks and comments lie between them.
    LexRecords records;
    int errors = error_count();

    try {
        module.tokens = tokenize(*module.file, module.imports.end, &records);
    } catch (const FatalError &) {
        return false;
    }

    module.comments = std::move(records.comments);

    // The comments before the file's first token, which the import pre-pass read past without recording them. That
    // token is lexed again, so an error in it is one the pre-pass reported already, and is reported once.
    LexRecords head;
    Token first = Lexer(*module.file, 0, &head).next();
    bool declaration = !first.is("import") && !first.is("export") && first.kind != TokenKind::Directive &&
                       first.kind != TokenKind::Eof;
    module.doc = module_doc_comment(head.comments, first.loc.line(), declaration, *module.file);

    // Wherever it stands, also on a line the build skips, as the file is the same in every build; the build stops
    // after lexing every module, so that no stage meets the line (spec 7.1).
    if (!report_unsupported_tokens(module.tokens) || error_count() > errors) {
        stop_since(errors);

        return false;
    }

    for (const Token &token : module.tokens) {
        if (token.kind == TokenKind::Directive) {
            auto continued = static_cast<uint32_t>(std::ranges::count(token.text, '\n'));
            module.directive_lines.emplace_back(token.loc.line(), token.loc.line() + continued);
        }
    }

    return true;
}

void drop_skipped_lines(Module &module, const std::vector<bool> &kept) {
    const std::vector<std::pair<uint32_t, uint32_t>> &lines = module.directive_lines;

    // A run starts after a line that is read and turns the lines after it off, and ends before the next line that
    // turns them on again.
    for (size_t k = 0; k < kept.size(); k++) {
        size_t end = k + 1;

        while (end < kept.size() && !kept[end]) {
            end++;
        }

        uint32_t last = end < kept.size() ? lines[end].first - 1 : module.tokens.back().loc.line();

        if (!kept[k] && (k == 0 || kept[k - 1]) && lines[k].second < last) {
            module.skipped.emplace_back(lines[k].second + 1, last);
        }
    }

    std::vector<Token> tokens;
    std::vector<std::pair<uint32_t, uint32_t>> kept_lines;
    bool active = true;  // the lines after the last preprocessor line met are kept
    size_t index = 0;

    for (const Token &token : module.tokens) {
        bool directive = token.kind == TokenKind::Directive;
        bool keep = token.kind == TokenKind::Eof || (active && !(directive && is_conditional_directive(token.text)));

        if (directive && keep) {
            kept_lines.push_back(lines[index]);
        }

        if (directive) {
            active = kept[index++];
        }

        (keep ? tokens : module.skipped_tokens).push_back(token);
    }

    module.tokens = std::move(tokens);
    module.directive_lines = std::move(kept_lines);
}

/**
 * The tokens from `begin` up to `end`, indexes into the module's tokens, with one space where the source has
 * whitespace or a comment between two, as C's preprocessor keeps them for `#` (C23 6.10.5.2).
 */
std::string Parser::tokens_text(size_t begin, size_t end) const {
    std::string text;

    for (size_t i = begin; i < end; i++) {
        const Token &before = _tokens[i > begin ? i - 1 : i];
        bool apart = i > begin && _tokens[i].loc.offset > before.loc.offset + before.text.size();
        text += (apart ? " " : "") + std::string(_tokens[i].text);
    }

    return text;
}

bool parse_module_declarations(Module &module, const TypeOracle &oracle) {
    try {
        Parser parser(module, oracle);
        parser.parse_translation_unit();

        return true;
    } catch (const FatalError &) {
        return false;
    }
}

bool parse_module_bodies(Module &module, const TypeOracle &oracle, bool recover) {
    try {
        bool ok = true;

        for (DeclGroup *group : module.ast.items) {
            if (group->kind != GroupKind::Impl) {
                ok = parse_group_bodies(module, oracle, *group, nullptr, recover) && ok;

                continue;
            }

            for (DeclGroup *item : group->impl->items) {
                ok = parse_group_bodies(module, oracle, *item, group->impl, recover) && ok;
            }
        }

        return ok;
    } catch (const FatalError &) {
        return false;
    }
}

bool parse_module_expressions(Module &module, const TypeOracle &oracle) {
    bool ok = true;  // no answer changed and no syntax error stopped a parse; others are reported and parsing goes on

    for (const PassOneAnswer &early : module.ast.pass_one_answers) {
        bool now = early.macro ? oracle.function_macro(early.module, early.name) != nullptr
                               : oracle.names_type(early.module, early.name, early.called);

        if (now == early.answer) {
            continue;
        }

        std::string read = early.macro ? "a call of the C macro" : early.answer ? "a type" : "a name";
        std::string made = early.macro ? "a Cove name" : now ? "a type" : "a value";
        std::string name = (early.module.empty() ? "" : early.module + "::") + early.name;
        error_stopping(early.loc, "Cove read '" + name + "' here as " + read + ", as it reads this declaration before "
                                  "the module's declarations and imports, which make it " + made + " (spec 2.3)");
        ok = false;
    }

    try {
        for (const DeferredParse &parse : module.ast.deferred) {
            Parser parser(module, oracle);
            parse(parser);
        }
    } catch (const FatalError &) {
        return false;
    }

    return ok;
}

Parser::Parser(Module &module, const TypeOracle &oracle)
    : _ast(module.ast), _tokens(module.tokens), _skipped(module.skipped_tokens), _oracle(oracle),
      _marks(module.token_marks), _type_words(module.type_words),
      _attribute_arguments(module.attribute_arguments), _in_test_file(module.is_test_file),
      _is_std_ops(module.name == "std::ops") {
    _marks.resize(_tokens.size());  // a module's later parsers keep its marks
}

/**
 * Give token `at` `role`, for cove fmt. An index past the tokens, which only the `;` of end_line_at_missing after an
 * error can be, is ignored: cove fmt formats nothing after an error. A trial (parses_as) marks nothing, as the parse
 * that is kept may read its tokens another way.
 */
void Parser::mark(size_t at, TokenRole role) {
    if (at < _marks.size() && !_trial) {
        _marks[at].role = role;
    }
}

/** Mark token `at` as the first of a declaration, statement, member, enumerator or impl or trait item. */
void Parser::mark_item(size_t at) {
    if (at < _marks.size() && !_trial) {
        _marks[at].item_start = true;
    }
}

/**
 * Mark the last token read as the end of a declaration's signature, or of a doc statement or label, if an end-of-line
 * comment there is its doc comment, as `cove check --index` gives it (Indexer::docs), so not that of an unnamed enum.
 *
 * @returns the place after that token.
 */
Loc Parser::end_signature(bool documented) {
    if (documented && _pos <= _marks.size() && !_trial) {
        _marks[_pos - 1].signature_end = true;
    }

    return previous_end_loc();
}

/** Mark the tokens from `begin` up to `end` Verbatim: C's preprocessor reads them, and cove fmt keeps their spacing. */
void Parser::mark_verbatim(size_t begin, size_t end) {
    for (size_t i = begin; i < end; i++) {
        mark(i, TokenRole::Verbatim);
    }
}

void Parser::parse_translation_unit() {
    push_scope();

    while (peek().kind != TokenKind::Eof) {
        if (DeclGroup *group = parse_top_level_item()) {
            _ast.items.push_back(group);
        }
    }

    pop_scope();
}

void Parser::parse_function_body(Decl *function, const ImplDecl *impl) {
    _in_body = true;
    _types_known = true;
    _pos = function->body_begin;
    push_type_params(function->type_params);

    if (impl == nullptr) {
        _self_scope = SelfScope::None;
    } else {
        _self_scope = function->has_self ? SelfScope::MethodBody : SelfScope::StaticBody;

        // A generic impl's type parameters are type names in its functions' bodies too (spec 8.6).
        for (const TypeParam &param : impl->type_params) {
            declare(param.name.name, true);
        }
    }

    for (const Param &param : function->type->params) {
        if (!param.name.name.empty()) {
            declare(param.name.name, false);
        }
    }

    if (function->has_va_param()) {
        declare(function->type->rare->va_param.name.name, false);
    }

    function->body = parse_compound();
    pop_scope();
    _self_scope = SelfScope::None;
}

const Token &Parser::peek(size_t ahead) const {
    if (ahead == 0 && _pos == _line_end) {
        return _line_end_token;
    }

    return _tokens[std::min(_pos + ahead, _tokens.size() - 1)];
}

const Token &Parser::advance() {
    // The `;` a line's end stands for is consumed without moving past the token after it.
    if (_pos == _line_end) {
        _line_end = SIZE_MAX;

        return _line_end_token;
    }

    if (_depth > NESTING_LIMIT) {
        fail_here("this nests more than " + std::to_string(NESTING_LIMIT) + " levels deep, the most Cove takes: split " +
                  "it, as over several variables or functions (spec 7.1)");
    }

    const Token &tok = _tokens[_pos];

    if (_pos + 1 < _tokens.size()) {
        _pos++;
    }

    return tok;
}

bool Parser::at(std::string_view spelling, size_t ahead) const {
    return peek(ahead).is(spelling);
}

bool Parser::at_identifier(size_t ahead) const {
    return peek(ahead).kind == TokenKind::Identifier;
}

bool Parser::accept(std::string_view spelling) {
    if (!at(spelling)) {
        return false;
    }

    advance();

    return true;
}

const Token &Parser::expect(std::string_view spelling, std::string_view context) {
    if (!at(spelling)) {
        std::string where = context.empty() ? "" : " " + std::string(context);
        fail_here("expected '" + std::string(spelling) + "'" + where + ", found " + describe(peek()));
    }

    return advance();
}

/**
 * Consume `;`. One missing before a token that starts a later line than the last one consumed, as at the end of a line
 * being typed, is reported and parsing goes on as if it were there; quietly when an error was reported at that token.
 */
void Parser::expect_semicolon(std::string_view context) {
    // The error at this token is reported already, one per place.
    if (_missing_at == _pos && !at(";")) {
        return;
    }

    if (at(";") || !on_later_line(peek().loc, previous_loc())) {
        expect(";", context);

        return;
    }

    report_missing("';' " + std::string(context));
}

/** The place of the last token consumed; the first token's before any. */
const Loc &Parser::previous_loc() const {
    return _tokens[_pos == 0 ? 0 : _pos - 1].loc;
}

/** The offset after the last token consumed. */
uint32_t Parser::previous_end() const {
    const Token &tok = _tokens[_pos == 0 ? 0 : _pos - 1];

    return tok.loc.offset + static_cast<uint32_t>(tok.text.size());
}

/** The place just after the last token consumed, on its line: where a signature ends, for cove check --index. */
Loc Parser::previous_end_loc() const {
    return loc_at(*previous_loc().file, previous_end());
}

/**
 * After a name reported missing, end the statement at the line's end when the next token starts a later line and could
 * go on with the expression, as `(`, `*` or `++` of a statement there would: the parser then reads a `;` before it, so
 * that line parses on its own. A token that closes or separates, as `)`, `,` or `}`, is left to what encloses the
 * expression.
 */
void Parser::end_line_at_missing() {
    constexpr auto CLOSERS = std::to_array<std::string_view>({")", "]", "}", ";", ",", ":"});
    bool closes = std::ranges::any_of(CLOSERS, [this](std::string_view closer) { return at(closer); });
    int open = 0;  // the brackets the statement opened before the missing name and has not closed, which hold it

    for (size_t i = _statement_start; i < _pos; i++) {
        const Token &token = _tokens[i];
        bool opens = token.is("(") || token.is("[") || token.is("{");
        open += opens ? 1 : token.is(")") || token.is("]") || token.is("}") ? -1 : 0;
    }

    if (on_later_line(peek().loc, previous_loc()) && !closes && open == 0) {
        _line_end_token = Token{";", peek().loc, TokenKind::Punct};
        _line_end = _pos;
    }
}

/** Report `expected <what>, found …` at the next token, which parsing goes on at, as if what it misses were there. */
void Parser::report_missing(const std::string &what) {
    error(peek().loc, "expected " + what + ", found " + describe(peek()));
    _missing_at = _pos;
}

/** Report `what` missing in a call's arguments, once per token; the statement up to there is then unfinished. */
void Parser::report_unfinished(const std::string &what) {
    if (_missing_at != _pos) {
        report_missing(what);
    }

    mark_unfinished(_tokens[_statement_start].loc, peek().loc);
}

Ident Parser::expect_identifier(std::string_view what) {
    if (!at_identifier()) {
        fail_here("expected " + std::string(what) + ", found " + describe(peek()));
    }

    const Token &tok = advance();

    return Ident{std::string(tok.text), tok.loc};
}

/** expect_identifier for a name this declaration declares: one containing `__` is reported (spec 3.6). */
Ident Parser::expect_declared_name(std::string_view what) {
    Ident name = expect_identifier(what);
    check_declared_name(name.name, name.loc);

    return name;
}

void Parser::fail_here(const std::string &message) const {
    fatal(peek().loc, message);
}

/** Skip from an opening bracket to just past its matching closing bracket. */
void Parser::skip_balanced() {
    Loc start = peek().loc;
    std::string_view open = peek().text;
    std::string_view close = open == "(" ? ")" : open == "[" ? "]" : "}";
    int depth = 0;

    do {
        if (peek().kind == TokenKind::Eof) {
            fatal(start, "'" + std::string(open) + "' is never closed");
        }

        if (at(open)) {
            depth++;
        } else if (at(close)) {
            depth--;
        }

        advance();
    } while (depth > 0);
}

/**
 * Parse an expression of a declaration with `parse` where every module's type names are known, in a body or pass 2;
 * else record `parse` with the parser's state for pass 2 (Ast::deferred), and skip to the expression's end
 * (expression_end), as record_function_body skips a body. Pass 2 restores the state, parses, and reports with
 * `expect(closer, context)` a parse that stops elsewhere, as the site does where the expression should end. At a
 * declaration on a later line after a missing `;`, or the end of the file, a `;` site's pass 1 goes on quietly and
 * pass 2 reports the missing `;` there, unless its parse ended the line there itself (end_line_at_missing); any other
 * end the site does not expect, pass 1 reports, as when it parsed in place.
 *
 * @param comma_ends - a `,` outside brackets ends the expression: an enumerator's value or a bit-field width.
 */
void Parser::parse_or_defer(std::string_view closer, std::string_view context, bool comma_ends,
                            const std::function<void(Parser &)> &parse) {
    if (_types_known) {
        parse(*this);

        return;
    }

    size_t end = expression_end(closer, comma_ends);
    std::vector<std::unordered_map<std::string, bool>> scopes(_scopes.begin() + 1, _scopes.end());
    auto site_end = [closer = std::string(closer), comma_ends](const Token &token) {
        return token.is(closer) || (comma_ends && token.is(","));
    };
    bool closes = _tokens[end].is(")") || _tokens[end].is("]") || _tokens[end].is("}");
    bool line_end = _tokens[end].kind == TokenKind::Eof || on_later_line(_tokens[end].loc, _tokens[end - 1].loc);
    _missing_at = site_end(_tokens[end]) || closes || !line_end ? _missing_at : end;

    // The file scope is not kept: in pass 2 the oracle answers for it from the collected declarations.
    _ast.deferred.push_back([begin = _pos, end, self_scope = _self_scope, impl = _impl,
                             statement_start = _statement_start, scopes, site_end, closer = std::string(closer),
                             context = std::string(context), parse](Parser &later) {
        later._pos = begin;
        later._self_scope = self_scope;
        later._impl = impl;
        later._statement_start = statement_start;
        later._scopes = scopes;
        later._types_known = true;
        later.push_scope();  // for what the expression itself declares, as a tag in `sizeof(struct S { … })`
        parse(later);

        if (later._pos != end) {
            later.expect(closer, context);
        } else if (!site_end(later.peek())) {
            later.report_missing("'" + closer + "' " + context);
        }
    });
    _pos = end;
}

/**
 * The first token from the cursor that ends an expression, decided from the tokens alone: outside brackets a `;`, a
 * closing bracket, a `,` when `comma_ends`, a token that starts a later line than the token before it and starts a
 * declaration (at_declaration_shape), as after a `;` missing at a line's end (expect_semicolon), or, where the site
 * holds an expression and no type name (a `;` or `,` site), a token that no expression goes on with
 * (starts_after_operand); the end of the file. A closing bracket of another kind than the innermost open one ends it
 * when it is the site's `closer`, where the expression's own parse in pass 2 stops and reports it; any other, and a
 * `;` inside parentheses or brackets, which never stands there, is reported there, so that no declaration after it is
 * skipped as part of the expression, as a bracket still open at the end of the file is where it opens (skip_balanced).
 */
size_t Parser::expression_end(std::string_view closer, bool comma_ends) const {
    std::vector<size_t> open;  // the brackets open at each token, innermost last
    std::vector<bool> calls;   // for each, whether it opens a call's arguments or an operator's operand, `sizeof(x)`
    bool expression_site = closer == ";" || comma_ends;
    bool call_closed = false;  // the last closing bracket closed one

    for (size_t i = _pos;; i++) {
        const Token &token = _tokens[i];
        std::string_view innermost = open.empty() ? "" : _tokens[open.back()].text;
        std::string_view close = innermost == "(" ? ")" : innermost == "[" ? "]" : "}";
        // The site's own `=` or `:` comes before an expression's first token.
        bool later_line = (i > _pos || expression_site) && on_later_line(token.loc, _tokens[i - 1].loc);
        bool closes = token.is(")") || token.is("]") || token.is("}");
        bool ends = token.is(";") || closes || (comma_ends && token.is(",")) ||
                    (later_line && at_declaration_shape(i - _pos)) ||
                    (expression_site && i > _pos && starts_after_operand(i, call_closed));
        bool stray = !open.empty() && ((closes && !token.is(close)) || (token.is(";") && close != "}"));

        if (token.kind == TokenKind::Eof && !open.empty()) {
            fatal(_tokens[open.back()].loc, "'" + std::string(innermost) + "' is never closed");
        }

        if (stray && (!closes || !token.is(closer))) {
            fatal(token.loc, "expected '" + std::string(close) + "', found " + describe(token));
        }

        if (token.kind == TokenKind::Eof || stray || (open.empty() && ends)) {
            return i;
        }

        if (closes) {
            call_closed = calls.back();
            open.pop_back();
            calls.pop_back();
        } else if (token.is("(") || token.is("[") || token.is("{")) {
            const Token &before = _tokens[i - 1];
            bool callee = before.kind == TokenKind::Identifier || before.is("]") || (before.is(")") && call_closed) ||
                          contains(OPERAND_KEYWORDS, before.text);
            calls.push_back(token.is("(") && callee);
            open.push_back(i);
        }
    }
}

/**
 * True if token `i` starts an operand where token `i - 1` ends one, which no expression goes on with outside brackets:
 * a name, a keyword other than a qualifier, which a generic's type argument may end with (`id<Point const>`), or a
 * constant other than a string literal, after a name, a constant other than a string literal, `true`, `false`,
 * `nullptr`, `]`, `}` or the `)` of a call (`call_closed`). A string literal goes on with a macro's name (`"%" PRId64`),
 * and the `)` of a cast with its operand.
 */
bool Parser::starts_after_operand(size_t i, bool call_closed) const {
    constexpr auto QUALIFIERS = std::to_array<std::string_view>({"const", "volatile", "restrict", "atomic"});
    auto value = [](const Token &token) {
        return token.kind == TokenKind::Identifier || token.kind == TokenKind::Number ||
               token.kind == TokenKind::CharLiteral;
    };
    const Token &before = _tokens[i - 1];
    const Token &token = _tokens[i];
    bool ends = value(before) || before.is("true") || before.is("false") || before.is("nullptr") || before.is("]") ||
                before.is("}") || (before.is(")") && call_closed);

    return ends && (value(token) || (token.kind == TokenKind::Keyword && !contains(QUALIFIERS, token.text)));
}

/**
 * True if the token `ahead` tokens on can start a declaration and never goes on with an expression outside brackets,
 * asking no oracle: a keyword only a type or declaration starts with, `impl`, `trait`, `[[`, a preprocessor line, or a
 * name path followed by a name.
 */
bool Parser::at_declaration_shape(size_t ahead) const {
    const Token &token = peek(ahead);

    if (token.kind == TokenKind::Keyword) {
        return contains(TYPE_START_KEYWORDS, token.text) || contains(DECLARATION_START_KEYWORDS, token.text) ||
               token.is("impl") || token.is("trait");
    }

    return token.kind == TokenKind::Directive || at_attribute_start(ahead) || at_identifier(ahead + path_length(ahead));
}

/** Diagnose Cove keywords that are misplaced here. */
void Parser::reject_unsupported_keyword() const {
    const Token &tok = peek();

    if (tok.is("import")) {
        fatal(tok.loc, "imports must come before all declarations and preprocessor lines (spec 2.1)");
    }

    if (tok.is("export")) {
        fatal(tok.loc, "export lines come right after the imports, before any declaration or preprocessor line (spec "
                       "2.1)");
    }

    if (tok.is("impl") || tok.is("trait")) {
        fatal(tok.loc, "'" + std::string(tok.text) + "' blocks are only allowed at file scope (spec 3)");
    }

    if (tok.is("defer")) {
        fatal(tok.loc, "'defer' stands directly in a block: not after a label or an attribute, and not as the body of "
                       "'if', 'else', a loop or a 'case' (spec 7.12)");
    }

    if (tok.is("compose")) {
        fatal(tok.loc, "'compose' declares a struct member; it is only allowed in a struct body (spec 5.1)");
    }
}

void Parser::push_scope() {
    _scopes.emplace_back();
}

void Parser::pop_scope() {
    _scopes.pop_back();
}

void Parser::declare(const std::string &name, bool is_type) {
    _scopes.back()[name] = is_type;
}

/** Push a scope in which each of `params` is a type name (spec 8.1, 8.2). */
void Parser::push_type_params(const std::vector<TypeParam> &params) {
    push_scope();

    for (const TypeParam &param : params) {
        declare(param.name.name, true);
    }
}

/** Number of tokens in the name path `ident (:: ident)*` starting `ahead` tokens on, or 0. */
size_t Parser::path_length(size_t ahead) const {
    if (!at_identifier(ahead)) {
        return 0;
    }

    size_t length = 1;

    while (at("::", ahead + length) && at_identifier(ahead + length + 1)) {
        length += 2;
    }

    return length;
}

/**
 * True if the name path starting `ahead` tokens on names a type.
 *
 * Unqualified names are looked up in local scopes first, then at file scope through the oracle. An answer the oracle
 * gives pass 1, before the module's declarations and imports are collected, is checked in pass 2 (note_answer). A name
 * nothing declares is one before type arguments, `List<int>`, unless `(` follows them (unknown_generic_end).
 */
bool Parser::path_names_type(size_t ahead) const {
    constexpr size_t UNQUALIFIED_LENGTH = 1; // `name`
    constexpr size_t QUALIFIED_LENGTH = 3;   // `module :: name`

    size_t length = path_length(ahead);

    // A path that goes on with `::` but no name yet is being typed further, and names no type (parse_name_path).
    if (at("::", ahead + length)) {
        return false;
    }

    if (length != UNQUALIFIED_LENGTH && length != QUALIFIED_LENGTH) {
        return false;
    }

    std::string_view module = length == QUALIFIED_LENGTH ? peek(ahead).text : "";
    std::string_view name = peek(ahead + length - 1).text;

    if (std::optional<bool> local = module.empty() ? local_is_type(std::string(name)) : std::nullopt) {
        return *local;
    }

    bool called = at("(", ahead + length);
    bool answer = _oracle.names_type(module, name, called);
    note_answer(peek(ahead).loc, module, name, false, called, answer);
    size_t end = answer ? 0 : unknown_generic_end(ahead);

    return answer || (end != 0 && !at("(", end) && at_type_name_start(ahead + length + 1));
}

/** Record an answer the oracle gave pass 1, which pass 2 asks again (Ast::pass_one_answers, spec 2.3). */
void Parser::note_answer(const Loc &loc, std::string_view module, std::string_view name, bool macro, bool called,
                         bool answer) const {
    if (!_types_known) {
        _ast.pass_one_answers.push_back(
            {loc, std::string(module), std::string(name), macro, called, answer});
    }
}

bool Parser::at_type_name_start(size_t ahead) const {
    const Token &tok = peek(ahead);

    if (tok.kind == TokenKind::Keyword) {
        return contains(TYPE_START_KEYWORDS, tok.text) || at_self_type(ahead);
    }

    return (path_names_type(ahead) && !at_args_then_scope(ahead + path_length(ahead))) || at_macro_type(ahead);
}

/**
 * The macro call `ahead` tokens on, a name and `(`, as a question writes it: the name, `(`, the tokens up to the
 * matching `)` (tokens_text), `)`; empty when the parentheses do not close.
 */
std::string Parser::macro_call_text(size_t ahead) const {
    size_t open = _pos + ahead + 1;
    int depth = 0;

    for (size_t i = open; i < _tokens.size() && _tokens[i].kind != TokenKind::Eof; i++) {
        depth += static_cast<int>(_tokens[i].is("(")) - static_cast<int>(_tokens[i].is(")"));

        if (depth == 0) {
            return std::string(peek(ahead).text) + "(" + tokens_text(open + 1, i) + ")";
        }
    }

    return "";
}

/**
 * libclang's answer for the call of a function-like macro `ahead` tokens on, `NAME(…)` or `m::NAME(…)` for one the
 * import `m` exports (spec 2.4); else null.
 */
const MacroAnswer *Parser::macro_answer(size_t ahead) const {
    constexpr size_t QUALIFIED_LENGTH = 3;  // `module :: name`

    size_t length = path_length(ahead);
    bool call = (length == 1 || length == QUALIFIED_LENGTH) && at("(", ahead + length);
    std::string text = call ? macro_call_text(ahead + length - 1) : "";

    if (text.empty()) {
        return nullptr;
    }

    std::string_view module = length == QUALIFIED_LENGTH ? peek(ahead).text : "";
    std::string_view name = peek(ahead + length - 1).text;
    TypeOracle::MacroPieces pieces;

    if (_oracle.function_macro(module, name) != nullptr) {
        std::vector<MacroPiece> split = *comma_pieces(ahead + length + 1);  // `text` tells that the `(` closes
        for (const MacroPiece &piece : split) {
            pieces.emplace_back(tokens_text(piece.begin, piece.end), at_type_name_start(piece.begin - _pos));
        }
    }

    const MacroAnswer *answer = _oracle.macro_call(
        module, name, text, pieces, [this](const std::string &local) { return local_is_type(local); });
    note_answer(peek(ahead).loc, module, name, true, true, answer != nullptr);

    return answer;
}

/** Whether `name`, or a tag as `struct foo`, is a type of a block or a parameter list here; nullopt for no local. */
std::optional<bool> Parser::local_is_type(const std::string &name) const {
    for (auto scope = _scopes.rbegin(); scope != _scopes.rend(); ++scope) {
        if (auto it = scope->find(name.substr(name.find(' ') + 1)); it != scope->end()) {
            return it->second;
        }
    }

    return std::nullopt;
}

/**
 * Declare what the macro call that `call`, null for none, is about declares, but for tags (spec 2.4): in the block it
 * stands in or the body of its loop, by `scope`, or, for nullopt, in its arguments, whose uses then name it.
 */
void Parser::declare_call_names(const MacroAnswer *call, std::optional<MacroAnswer::Scope> scope) {
    for (const MacroAnswer::Declared &name : call != nullptr ? call->declares : decltype(call->declares){}) {
        if ((scope ? name.scope == *scope : name.args.find_first_of("d?") != std::string::npos) &&
            name.name.find(' ') == std::string::npos) {
            declare(name.name, name.kind == CKind::Typedef);
        }
    }
}

/** True at a call of a function-like macro that names a type, `VEC(int)` (spec 2.4). */
bool Parser::at_macro_type(size_t ahead) const {
    const MacroAnswer *answer = macro_answer(ahead);

    return answer != nullptr && answer->type != nullptr;
}

/**
 * True at `Stack<int>::`: a generic struct's type arguments before the `::` of one of its impl functions, an
 * expression, which no type name can start (spec 8.6), or a trait's before one of its functions, `Matrix<float>::`
 * (spec 3.4); also at `Self<int>::`, which resolution rejects (spec 8.3).
 */
bool Parser::at_generic_head(size_t ahead) const {
    bool self = at("Self", ahead);

    return at_args_then_scope(ahead + (self ? 1 : path_length(ahead))) &&
           (self || path_names_type(ahead) || at_generic_name(ahead));
}

/** True at a `<…>` that `::` follows, as after the name of a generic head (at_generic_head). */
bool Parser::at_args_then_scope(size_t ahead) const {
    size_t end = at("<", ahead) ? angle_list_end(ahead) : 0;

    return end != 0 && at("::", end);
}

/**
 * True at `( type-name`: the parenthesis is followed by something that starts a type name, or the shape `( name ) {`,
 * which can only be a compound literal because `(x){` is never an expression. The second case reads an unknown name
 * there as a type, as force_type_name does for `name name`, so that resolution reports it as one (spec 2.4).
 */
bool Parser::at_parenthesized_type() const {
    size_t length = path_length(1);

    return at("(") && (at_type_name_start(1) || (length > 0 && at(")", 1 + length) && at("{", 2 + length)));
}

/**
 * Decide whether the block item `ahead` tokens on is a declaration.
 *
 * @param force_type_name - set when the item is `name name ...`, which is never a valid expression, so the first
 * name must be a type even though it is unknown (typically a typedef from a C header), and for `Name<Arg> name`, whose
 * first argument is a name alone or before a `*`, when nothing declares any of the three, as a comparison's must be;
 * for a name nothing declares before a pointer declarator (at_pointer_declarator); and for an unknown name after a
 * qualifier or storage class, where a name, `*` or `<` follows it. Not where the second name starts a statement.
 */
bool Parser::at_declaration_start(bool &force_type_name, size_t ahead) const {
    size_t start = skip_attribute_tokens(ahead);
    size_t i = start;

    while (contains(TYPE_START_KEYWORDS, peek(i).text) || contains(DECLARATION_START_KEYWORDS, peek(i).text)) {
        i++;
    }

    size_t after = i + path_length(i);

    if (i > start || at_self_type(i)) {
        force_type_name = after > i && (at_identifier(after) || at("*", after) || at("<", after));

        return true;
    }

    force_type_name = false;

    if (!at_identifier(i) || at(":", i + 1)) {
        return false;
    }

    if (path_names_type(i)) {
        return !at_args_then_scope(after);
    }

    if (at_macro_type(i)) {
        size_t close = comma_pieces(after + 1)->back().end;

        return !_tokens[close + 1].is(";") || macro_answer(i)->declares.empty();  // `TAGDEF(foo);` declares a tag
    }

    size_t arg = after + 1 + path_length(after + 1);
    bool named = at(",", arg) || at("<", arg) || at(">", arg) || at(">>", arg) || at("*", arg);
    size_t end = named && is_undeclared(after + 1) ? unknown_generic_end(i) : 0;
    force_type_name = (at_identifier(after) && !starts_statement(i, after)) ||
                      (end != 0 && at_identifier(end) && is_undeclared(end)) ||
                      (at_pointer_declarator(end != 0 ? end : after) && is_undeclared(i));

    return force_type_name;
}

/**
 * True if the name `ahead` tokens on, after the name `first` that is no type, starts a statement after a missing `;`:
 * it is on a later line, and is not declared there. It is where a brace list follows its `=`, which C assigns to
 * nothing, and where nothing declares either name and it goes on as a declarator does.
 */
bool Parser::starts_statement(size_t first, size_t ahead) const {
    constexpr auto DECLARATOR_NEXT = std::to_array<std::string_view>({"=", ";", ",", "["});

    bool both = is_undeclared(first) && is_undeclared(ahead);
    bool declared = both ? contains(DECLARATOR_NEXT, peek(ahead + 1).text) : at("=", ahead + 1) && at("{", ahead + 2);

    return _types_known && on_later_line(peek(ahead).loc, peek(ahead - 1).loc) && !declared;
}

/**
 * True if the tokens `ahead` tokens on, after a name nothing declares, are a declarator that starts with `*`, or a
 * function pointer's, `(*name)(`, and no operand: `=` follows it, as C assigns to no product and no call's result, or
 * `;` or `,`, where nothing declares its name either. On a later line, `*p = 1;` follows a missing `;`.
 */
bool Parser::at_pointer_declarator(size_t ahead) const {
    size_t name = declarator_name(ahead);
    bool function = at(")", name + 1) && at("(", name + 2);
    bool pointer = at("*", ahead) || (function && at("(", ahead) && at("*", ahead + 1));
    size_t end = ahead;

    if (!pointer || on_later_line(peek(ahead).loc, peek(ahead - 1).loc) || !at_identifier(name) || at("(", name - 1)) {
        return false;
    }

    // Past the name, the `)` after it, array sizes and a function pointer's parameters.
    for (int depth = 0; (end <= name || depth > 0 || at("[", end) || (at("(", end) && at(")", end - 1))) &&
                        peek(end).kind != TokenKind::Eof; end++) {
        depth += at("(", end) || at("[", end) ? 1 : at(")", end) || at("]", end) ? -1 : 0;
    }

    bool call = function && !at(")", name + 3) && !at_type_name_start(name + 3);

    return at("=", end) || (!call && (at(";", end) || at(",", end)) && is_undeclared(name));
}

/**
 * True if the name path `ahead` tokens on names a generic function or a trait that no local hides, so a `<` after it
 * starts type arguments (spec 8.3); also at a name nothing declares, before type arguments and `(`: `twice<int>(2)`.
 */
bool Parser::at_generic_name(size_t ahead) const {
    constexpr size_t UNQUALIFIED_LENGTH = 1; // `name`
    constexpr size_t QUALIFIED_LENGTH = 3;   // `module :: name`

    size_t length = path_length(ahead);

    if (size_t end = unknown_generic_end(ahead); end != 0 && at("(", end) && at_type_name_start(ahead + length + 1)) {
        return true;
    }

    if (length == QUALIFIED_LENGTH) {
        return _oracle.names_generic(peek(ahead).text, peek(ahead + 2).text);
    }

    if (length != UNQUALIFIED_LENGTH) {
        return false;
    }

    std::string name(peek(ahead).text);

    return std::ranges::none_of(_scopes, [&](const auto &scope) { return scope.contains(name); }) &&
           _oracle.names_generic("", name);
}

/**
 * The offset just past the `>` that closes the `<` `ahead` tokens on, a `>>` counting as two, with balanced
 * parentheses and brackets skipped; 0 if a `;`, a brace, the end of the file or an unbalanced bracket comes first, or
 * a `>>` closes more lists than are open.
 */
size_t Parser::angle_list_end(size_t ahead) const {
    int depth = 0;
    int brackets = 0;

    for (size_t i = ahead; peek(i).kind != TokenKind::Eof && !at(";", i) && !at("{", i) && !at("}", i); i++) {
        brackets += at("(", i) || at("[", i) ? 1 : at(")", i) || at("]", i) ? -1 : 0;

        if (brackets == 0) {
            depth += at("<", i) ? 1 : at(">", i) ? -1 : at(">>", i) ? -2 : 0;
        }

        // A `>` that closes the list, or one bracket or `>>` too many, ends the search.
        if (brackets < 0 || (brackets == 0 && depth <= 0)) {
            return brackets == 0 && depth == 0 ? i + 1 : 0;
        }
    }

    return 0;
}

/**
 * True if no declaration this file sees has the name path `ahead` tokens on, `name` or `module::name`; false in pass 1,
 * which does not know the declarations.
 */
bool Parser::is_undeclared(size_t ahead) const {
    constexpr size_t UNQUALIFIED_LENGTH = 1; // `name`
    constexpr size_t QUALIFIED_LENGTH = 3;   // `module :: name`

    size_t length = path_length(ahead);
    std::string head(peek(ahead).text);

    if (!_types_known || (length != UNQUALIFIED_LENGTH && length != QUALIFIED_LENGTH) ||
        std::ranges::any_of(_scopes, [&](const auto &scope) { return scope.contains(head); })) {
        return false;
    }

    return length == QUALIFIED_LENGTH ? !_oracle.declares(head, peek(ahead + 2).text) : !_oracle.declares("", head);
}

/**
 * For a name path `ahead` tokens on that nothing declares and a `<…>` that closes follows, the offset past its `>`,
 * else 0. With a type after its `<`, it is a generic that is not imported, as no comparison has a type as its operand.
 */
size_t Parser::unknown_generic_end(size_t ahead) const {
    size_t open = ahead + path_length(ahead);

    return at("<", open) && is_undeclared(ahead) ? angle_list_end(open) : 0;
}

/**
 * True at `<` starting a call's type arguments after `.name` or a qualified name (spec 8.6): the next token starts a
 * type name, which no comparison's operand can, and the matching `>` is directly followed by `(` or, where the name may
 * be a value (`as_value`), by a `,` or `)`, which C allows after no `>` (spec 7.9).
 */
bool Parser::at_call_type_args(bool as_value) const {
    size_t end = at("<") && at_type_name_start(1) ? angle_list_end(0) : 0;

    return end != 0 && (at("(", end) || (as_value && (at(",", end) || at(")", end))));
}

/** True at the `<` of a vector's lane count, `<4>` (spec 7.11): a number, which no type argument starts. */
bool Parser::at_lane_count(size_t ahead) const {
    return at("<", ahead) && peek(ahead + 1).kind == TokenKind::Number;
}

/** True for `Self` used as a type (spec 3.1): `Self v`, `(Self){ ... }`, but not a call head `Self::new()`. */
bool Parser::at_self_type(size_t ahead) const {
    return at("Self", ahead) && !at("::", ahead + 1) && !at_generic_head(ahead);
}

/** Parse `ident (:: ident)*`; the first segment may be `Self` inside an impl or trait (spec 3.1). */
NamePath Parser::parse_name_path() {
    NamePath path;

    if (at("Self")) {
        if (_self_scope == SelfScope::None) {
            fail_here("'Self' can only be used inside an impl or trait (spec 3.1)");
        }

        path.segments.push_back(Ident{"Self", advance().loc});
    } else {
        path.segments.push_back(expect_identifier("a name"));
    }

    continue_name_path(path);

    return path;
}

/** The segments after `::` that follow `path`, or in a body an empty one for a name not yet typed after it. */
void Parser::continue_name_path(NamePath &path) {
    while (at("::") && at_identifier(1)) {
        advance();
        path.segments.push_back(expect_identifier("a name"));
    }

    // A name not yet typed after `::` in a body: the path ends with an empty segment, which no stage looks up.
    if (_in_body && at("::")) {
        Loc colons = advance().loc;
        report_missing("a name after '::'");
        end_line_at_missing();
        path.segments.push_back(Ident{"", colons});
    }
}

bool Parser::at_attribute_start(size_t ahead) const {
    return at("[", ahead) && at("[", ahead + 1);
}

/** Return the offset just past any attribute specifiers starting `ahead` tokens on. */
size_t Parser::skip_attribute_tokens(size_t ahead) const {
    while (at_attribute_start(ahead)) {
        int depth = 0;

        do {
            if (peek(ahead).kind == TokenKind::Eof) {
                return ahead;
            }

            depth += at("[", ahead) ? 1 : at("]", ahead) ? -1 : 0;
            ahead++;
        } while (depth > 0);
    }

    return ahead;
}

/** Parse zero or more attribute specifiers, `[[a, b(1)]] [[c]]`, at `place`. */
Attributes Parser::parse_attributes(AttributePlace place) {
    Attributes attrs;

    while (at_attribute_start()) {
        advance();
        advance();

        while (!at("]")) {
            if (accept(",")) {
                continue;
            }

            attrs.push_back(parse_attribute(place));

            if (!at(",") && !at("]")) {
                fail_here("expected ',' or ']]' in attribute list, found " + describe(peek()));
            }
        }

        expect("]", "to close the attribute list");
        expect("]", "to close the attribute list");
    }

    return attrs;
}

/**
 * Parse one attribute at `place`, `nodiscard` or `gnu::cold` with its arguments, and report one the supported C leaves
 * out there (spec 7.1). Its prefix and name are canonical, C's `__name__` form unwrapped (C23 6.7.13.1), and its
 * spelling is as written.
 */
Attribute Parser::parse_attribute(AttributePlace place) {
    auto take_name = [&]() {
        if (!at_identifier() && peek().kind != TokenKind::Keyword) {
            fail_here("expected an attribute name, found " + describe(peek()));
        }

        return std::string(advance().text);
    };

    Attribute attr;
    attr.loc = peek().loc;
    attr.spelling = take_name();
    attr.name = canonical_attribute_name(attr.spelling);

    if (accept("::")) {
        std::string second = take_name();
        attr.prefix = attr.name;
        attr.spelling += "::" + second;
        attr.name = canonical_attribute_name(second);
    }

    if (attr.spelling == "vector") {
        fatal(attr.loc, "a vector type is written with its lane count after the lane type, as in 'typedef float<4> "
                        "Vec4;' or 'float<4> v;', not with [[vector(n)]] (spec 7.11)");
    }

    if (attr.spelling == "exact" && place != AttributePlace::Parameter) {
        fatal(attr.loc, "'[[exact]]' goes before a parameter's type and its other specifiers, as in 'bool same([[exact]] "
                        "int a, [[exact]] int b)' (spec 7.13)");
    }

    if (attr.spelling == "inline" && place == AttributePlace::Parameter) {
        error(attr.loc, "'[[inline]]' forces the calls of a statement; write 'inline' among a parameter's specifiers "
                        "to give each function it receives a copy of the generic (spec 8.1)");
    }

    if (attr.spelling == "commutative" &&
        (place != AttributePlace::Declaration || _impl == nullptr || !_impl->is_trait_impl())) {
        error(attr.loc, COMMUTATIVE_PLACE_ERROR);
    }

    if (attr.spelling == "cpu" && place != AttributePlace::Declaration) {
        error(attr.loc, CPU_PLACE_ERROR);
    }

    std::string gnu = attr.prefix == "gnu" ? attr.name : "";

    if (gnu == "mode" || gnu == "transparent_union" || gnu == "cleanup") {
        error(attr.loc, gnu == "mode" ? "'[[gnu::mode]]' changes a type in a way Cove does not see: write the type it "
                                        "gives, as 'int8_t' (spec 7.1)"
                        : gnu == "cleanup" ? "'[[gnu::cleanup]]' is not Cove: write 'defer f(&x);' after the "
                                             "declaration (spec 7.12)"
                                           : "'[[gnu::transparent_union]]' has no Cove form: declare the union and "
                                             "the functions that take it in a C header (spec 7.1)");
    }

    if (gnu == "vector_size" && place != AttributePlace::TypedefName) {
        error(attr.loc, "'[[gnu::vector_size]]' makes a vector type only after a typedef's name, as in 'typedef float "
                        "v4 [[gnu::vector_size(16)]];'; write 'float<4>' elsewhere (spec 7.11)");
    }

    if (attr.spelling == "doc" || attr.spelling == "optional") {
        error(attr.loc, attr.spelling == "doc" ? "'doc' documents C names in a statement of its own at file scope, as "
                                                 "'[[doc(memcpy)]];' (spec 2.8)"
                                               : "'optional' follows 'doc(…)' in a doc statement at file scope, as "
                                                 "'[[doc(FP_FAST_FMA), optional]];' (spec 2.8)");
    }

    // A C compiler ignores an unknown attribute with a warning, so a misspelled [[tset]] would be silent.
    if (attr.prefix.empty() && !is_cove_attribute(attr) && find_word(WordKind::Attribute, attr.name) == nullptr) {
        error(attr.loc, "unknown attribute '" + attr.spelling + "': Cove's are export, discardable, inline, test, "
                        "bench, exact, cpu and commutative, C23's deprecated, fallthrough, maybe_unused, "
                        "nodiscard, noreturn, unsequenced and reproducible; a compiler's own takes its prefix, as "
                        "gnu::cold does (spec 7.1)");
    }

    if (accept("(")) {
        attr.has_args = true;
        std::optional<std::vector<MacroPiece>> pieces = comma_pieces();

        if (!pieces) {
            fail_here("expected ')' to close the attribute's arguments");
        }

        for (const MacroPiece &piece : *pieces) {
            attr.args.push_back(tokens_text(piece.begin, piece.end));
        }

        mark_verbatim(pieces->front().begin, pieces->back().end);
        _attribute_arguments.emplace_back(pieces->front().begin, pieces->back().end);
        _pos = pieces->back().end;
        expect(")", "to close the attribute's arguments");
    }

    return attr;
}

} // namespace cove
