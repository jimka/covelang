// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include <algorithm>
#include <array>

#include "parse/parser_internal.h"
#include "support/diag.h"

namespace cove {

namespace {

/** Keywords that can begin a type name (C23 specifier-qualifier-list). */
constexpr auto TYPE_START_KEYWORDS = std::to_array<std::string_view>({
    "void",          "char",          "short",         "int",           "long",          "float",
    "double",        "signed",        "unsigned",      "bool",          "_Bool",         "_Complex",
    "_Imaginary",    "_Decimal32",    "_Decimal64",    "_Decimal128",   "_BitInt",       "struct",
    "union",         "enum",          "typeof",        "typeof_unqual", "_Atomic",       "const",
    "volatile",      "restrict",      "alignas",       "_Alignas",      "__int128",      "int128_t",
    "uint128_t",
});

/** The keywords whose parenthesized operand ends an operand, as a call's arguments do: `sizeof(x)`, `_Generic(…)`. */
constexpr auto OPERAND_KEYWORDS = std::to_array<std::string_view>({"sizeof", "alignof", "_Alignof", "_Generic"});

/** Keywords that can begin a declaration but not a type name. */
constexpr auto DECLARATION_START_KEYWORDS = std::to_array<std::string_view>({
    "typedef",        "extern",         "static",         "auto",           "register",       "thread_local",
    "_Thread_local",  "constexpr",      "inline",         "_Noreturn",      "static_assert",  "_Static_assert",
});

/** The attributes C23 defines without a prefix (6.7.13), each also spelled `__name__`; any other is Cove's or an error. */
constexpr auto C23_ATTRIBUTES = std::to_array<std::string_view>({
    "deprecated", "fallthrough", "maybe_unused", "nodiscard", "noreturn", "_Noreturn", "unsequenced", "reproducible",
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
 * Pass 2 for one group: parse the body of each function it defines, in `impl` or at file scope (null).
 *
 * @param recover - go on after a body with a syntax error, which then keeps no body, instead of throwing.
 * @returns false if a body had a syntax error, already reported.
 */
bool parse_group_bodies(Module &module, const TypeOracle &oracle, const DeclGroup &group, const ImplDecl *impl,
                        bool recover) {
    bool ok = true;

    for (Decl *decl : group.decls) {
        if (!decl->has_body) {
            continue;
        }

        // A parser for each body, so that one that stops halfway leaves no scope behind for the next.
        try {
            Parser parser(module, oracle);
            parser.parse_function_body(decl, impl);
        } catch (const FatalError &) {
            if (!recover) {
                throw;
            }

            ok = false;
        }
    }

    return ok;
}

/**
 * Report a line that defines, removes, saves or restores a macro, `word` saying which (macro_directive): a Cove file
 * holds no macros of its own, and the error says what to write instead (spec 2.4).
 */
void report_macro_directive(const Loc &loc, const std::string &word) {
    std::string instead =
        word == "define"
            ? "use 'constexpr' or an 'enum' for a constant, an 'inline' function or a generic for a function-like "
              "macro, a 'typedef' for a type, a '-D' flag in 'cflags' for a configuration macro such as '_GNU_SOURCE', "
              "or a C header brought in with 'import c' for a macro that has to stay a macro"
            : "a Cove file defines no macros; change a header's macro in a C header of your own, brought in with "
              "'import c' or '#include'";
    error(loc, "'#" + word + "' cannot be used in a Cove file: " + instead + " (spec 2.4)");
}

} // namespace

std::vector<DirectivePlace> directive_places(const std::vector<Token> &tokens) {
    std::vector<DirectivePlace> places;
    std::vector<bool> scopes;  // per open brace, whether it opens a C scope: an impl's or trait's body, always the
                               // first, does not
    bool items_next = false;   // the next brace opens an impl's or trait's body
    bool begun = false;        // a declaration among the items has begun and not ended
    bool to_semicolon = false; // it is a typedef or has an `=`, so it ends at its `;`, not at a `}`

    for (const Token &token : tokens) {
        bool in_scope = !scopes.empty() && scopes.back();

        if (token.kind == TokenKind::Directive) {
            places.push_back(in_scope || begun    ? DirectivePlace::Inside
                             : !scopes.empty()     ? DirectivePlace::Items
                                                   : DirectivePlace::FileScope);
        } else if (token.is("{")) {
            scopes.push_back(in_scope || !items_next);
            begun = in_scope || !items_next;
            items_next = false;
        } else if (token.is("}") && !scopes.empty()) {
            bool closed_scope = scopes.back();
            scopes.pop_back();
            begun = (!scopes.empty() && scopes.back()) || (closed_scope && to_semicolon);
            to_semicolon = to_semicolon && begun;
        } else if (!in_scope) {
            items_next = items_next || token.is("impl") || token.is("trait");
            begun = !token.is(";");
            to_semicolon = begun && (to_semicolon || token.is("=") || token.is("typedef"));
        }
    }

    return places;
}

namespace {

/**
 * Each `#include` of a C file in `tokens` that does not stand between declarations, at file scope or among an impl's
 * or trait's items, which the generated C puts at file scope (spec 2.4): one inside a function, struct, union or enum
 * body, an initializer or any other declaration. A `.cove` file's `#include` is left to the parser, which reports it.
 */
std::vector<Loc> misplaced_includes(const std::vector<Token> &tokens) {
    std::vector<Loc> misplaced;
    std::vector<DirectivePlace> places = directive_places(tokens);
    size_t index = 0;

    for (const Token &token : tokens) {
        bool inside = token.kind == TokenKind::Directive && places[index++] == DirectivePlace::Inside;

        if (inside && is_include_directive(token.text) && !includes_cove_file(token.text)) {
            misplaced.push_back(token.loc);
        }
    }

    return misplaced;
}

} // namespace

bool lex_module(Module &module) {
    // From the end of the import section's last `;`, so that a comment before the first declaration is recorded too:
    // only blanks and comments lie between them.
    const std::vector<Import> &imports = module.imports.imports;
    LexRecords records;

    try {
        module.tokens = tokenize(*module.file, imports.empty() ? 0 : imports.back().end.offset + 1, &records);
    } catch (const FatalError &) {
        return false;
    }

    module.comments = std::move(records.comments);

    // Wherever it stands, also on a line the build skips, as the file is the same in every build; the stages after go
    // on without the line, so they report their own errors too.
    std::erase_if(module.tokens, [&](const Token &token) {
        std::string word = token.kind == TokenKind::Directive ? macro_directive(token.text) : "";

        if (!word.empty()) {
            report_macro_directive(token.loc, word);
        }

        return !word.empty();
    });

    for (const Token &token : module.tokens) {
        if (token.kind == TokenKind::Directive) {
            auto continued = static_cast<uint32_t>(std::ranges::count(token.text, '\n'));
            module.directive_lines.emplace_back(token.loc.line, token.loc.line + continued);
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

        uint32_t last = end < kept.size() ? lines[end].first - 1 : module.tokens.back().loc.line;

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

bool report_misplaced_includes(const Module &module) {
    std::vector<Loc> misplaced = misplaced_includes(module.tokens);

    for (const Loc &loc : misplaced) {
        error_stopping(loc, "an #include inside a declaration or a body cannot be read where it stands; define the "
                            "list as a macro in a header, as in '#define OPS(X) X(1) X(2)', and expand it here, as in "
                            "'OPS(CASE)' (spec 2.4)");
    }

    return misplaced.empty();
}

void report_u8_literals(const Module &module) {
    for (const Token &token : module.tokens) {
        bool literal = token.kind == TokenKind::StringLiteral || token.kind == TokenKind::CharLiteral;

        if (literal && token.text.starts_with("u8")) {
            error(token.loc, token.kind == TokenKind::StringLiteral
                                 ? "a 'u8' string literal is not Cove, as C23 and clang 18 give it different types; "
                                   "write a plain literal, \"…\", which gcc and clang encode in UTF-8, or a Str "
                                   "with std (spec 2.4)"
                                 : "a 'u8' character constant is not Cove, as 'u8' string literals are not; write "
                                   "the unsigned char it is, '(unsigned char)'a'' (spec 2.4)");
        }
    }
}

/**
 * The tokens from `begin` up to `end`, indexes into the module's tokens, with one space where the source has
 * whitespace or a comment between two, as C's preprocessor keeps them for `#` (C23 6.10.4.2).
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
        MacroScope scope = early.in_header ? MacroScope::Types : MacroScope::Code;
        bool now = early.macro ? oracle.function_macro(early.module, early.name, scope) != nullptr
                               : oracle.names_type(early.module, early.name, scope);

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
    : _ast(module.ast), _tokens(module.tokens), _oracle(oracle), _in_test_file(module.is_test_file) {}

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
        declare(function->type->va_param.name.name, false);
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

    if (at(";") || peek().loc.line <= previous_loc().line) {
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

    if (peek().loc.line > previous_loc().line && !closes && open == 0) {
        _line_end_token = Token{TokenKind::Punct, ";", peek().loc};
        _line_end = _pos;
    }
}

/** Report `expected <what>, found …` at the next token, which parsing goes on at, as if what it misses were there. */
void Parser::report_missing(const std::string &what) {
    error(peek().loc, "expected " + what + ", found " + describe(peek()));
    _missing_at = _pos;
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
    bool line_end = _tokens[end].kind == TokenKind::Eof || _tokens[end].loc.line > _tokens[end - 1].loc.line;
    _missing_at = site_end(_tokens[end]) || closes || !line_end ? _missing_at : end;

    // The file scope is not kept: in pass 2 the oracle answers for it from the collected declarations.
    _ast.deferred.push_back([begin = _pos, end, printed = _printed, self_scope = _self_scope, impl = _impl,
                             statement_start = _statement_start, scopes, site_end, closer = std::string(closer),
                             context = std::string(context), parse](Parser &later) {
        later._pos = begin;
        later._printed = printed;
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
        bool later_line = (i > _pos || expression_site) && token.loc.line > _tokens[i - 1].loc.line;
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
    constexpr auto QUALIFIERS = std::to_array<std::string_view>({"const", "volatile", "restrict", "_Atomic"});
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

    if (tok.is("import") || (tok.kind == TokenKind::Identifier && tok.text == "export" && peek(1).is("import"))) {
        fatal(tok.loc, "imports must come before all declarations and preprocessor lines (spec 2.1)");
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
 * gives pass 1, before the module's declarations and imports are collected, is checked in pass 2 (note_answer).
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

    for (auto scope = _scopes.rbegin(); module.empty() && scope != _scopes.rend(); ++scope) {
        if (auto it = scope->find(std::string(name)); it != scope->end()) {
            return it->second;
        }
    }

    bool answer = _oracle.names_type(module, name, c_scope());
    note_answer(peek(ahead).loc, module, name, false, answer);

    return answer;
}

/** Record an answer the oracle gave pass 1, which pass 2 asks again (Ast::pass_one_answers, spec 2.3). */
void Parser::note_answer(const Loc &loc, std::string_view module, std::string_view name, bool macro,
                         bool answer) const {
    if (!_types_known) {
        _ast.pass_one_answers.push_back(
            {loc, std::string(module), std::string(name), c_scope() == MacroScope::Types, macro, answer});
    }
}

bool Parser::at_type_name_start(size_t ahead) const {
    const Token &tok = peek(ahead);

    if (tok.kind == TokenKind::Keyword) {
        return contains(TYPE_START_KEYWORDS, tok.text) || at_self_type(ahead);
    }

    return (path_names_type(ahead) && !at_generic_head(ahead)) || at_macro_type(ahead);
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
    const MacroAnswer *answer = _oracle.macro_call(module, name, c_scope(), text);
    note_answer(peek(ahead).loc, module, name, true, answer != nullptr);

    return answer;
}

/**
 * Where the C that Cove prints for the text being parsed reads a macro (spec 2.4): the module's `.c`, after its own
 * lines, or a header, which they never reach.
 */
MacroScope Parser::c_scope() const {
    return _printed == Printed::InPlace ? MacroScope::Code : MacroScope::Types;
}

/**
 * True if the file-scope declaration that starts here is `static`: its storage class is among its tokens up to its
 * declarator's `=` or `;`, or a function's body, outside brackets, as a member's or a parameter's is not.
 */
bool Parser::declares_static() const {
    int depth = 0;

    for (size_t i = _pos; i < _tokens.size() && _tokens[i].kind != TokenKind::Eof; i++) {
        const Token &token = _tokens[i];
        bool body = depth == 0 && token.is("{") && i > _pos && _tokens[i - 1].is(")");

        if (depth == 0 && (token.is(";") || token.is("=") || body)) {
            return false;
        }

        if (depth == 0 && token.is("static")) {
            return true;
        }

        depth += static_cast<int>(token.is("(") || token.is("[") || token.is("{")) -
                 static_cast<int>(token.is(")") || token.is("]") || token.is("}"));
    }

    return false;
}

/** True at a call of a function-like macro that names a type, `VEC(int)` (spec 2.4). */
bool Parser::at_macro_type(size_t ahead) const {
    const MacroAnswer *answer = macro_answer(ahead);

    return answer != nullptr && answer->type != nullptr;
}

/**
 * True at `Stack<int>::`: a generic struct's type arguments before the `::` of one of its impl functions, an
 * expression, which no type name can start (spec 8.6); also at `Self<int>::`, which resolution rejects (spec 8.3).
 */
bool Parser::at_generic_head(size_t ahead) const {
    bool self = at("Self", ahead);
    size_t args = ahead + (self ? 1 : path_length(ahead));
    size_t end = (self || path_names_type(ahead)) && at("<", args) ? angle_list_end(args) : 0;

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
 * name must be a type even though it is unknown (typically a typedef from a C header).
 */
bool Parser::at_declaration_start(bool &force_type_name, size_t ahead) const {
    size_t i = skip_attribute_tokens(ahead);
    const Token &tok = peek(i);
    force_type_name = false;

    if (tok.kind == TokenKind::Keyword) {
        return contains(TYPE_START_KEYWORDS, tok.text) || contains(DECLARATION_START_KEYWORDS, tok.text) ||
               at_self_type(i);
    }

    if (tok.kind != TokenKind::Identifier || at(":", i + 1)) {
        return false;
    }

    if (path_names_type(i)) {
        return !at_generic_head(i);
    }

    if (at_macro_type(i)) {
        return true;
    }

    force_type_name = at_identifier(i + path_length(i));

    return force_type_name;
}

/**
 * True if the name path `ahead` tokens on names a generic function that no local hides, so a `<` after it starts type
 * arguments (spec 8.3).
 */
bool Parser::at_generic_function(size_t ahead) const {
    constexpr size_t UNQUALIFIED_LENGTH = 1; // `name`
    constexpr size_t QUALIFIED_LENGTH = 3;   // `module :: name`

    size_t length = path_length(ahead);

    if (length == QUALIFIED_LENGTH) {
        return _oracle.names_generic_function(peek(ahead).text, peek(ahead + 2).text);
    }

    if (length != UNQUALIFIED_LENGTH) {
        return false;
    }

    std::string name(peek(ahead).text);

    return std::ranges::none_of(_scopes, [&](const auto &scope) { return scope.contains(name); }) &&
           _oracle.names_generic_function("", name);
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

    return path;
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

/** Parse zero or more attribute specifiers, `[[a, b(1)]] [[c]]`; `on_parameter` before a parameter's type. */
Attributes Parser::parse_attributes(bool on_parameter) {
    Attributes attrs;

    while (at_attribute_start()) {
        advance();
        advance();

        while (!at("]")) {
            if (accept(",")) {
                continue;
            }

            attrs.push_back(parse_attribute(on_parameter));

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
 * Parse one attribute, `nodiscard` or `gnu::cold` with its arguments; `[[exact]]` only when `on_parameter`. Its prefix
 * and name are canonical, C's `__name__` form unwrapped (C23 6.7.13.1), and its spelling is as written.
 */
Attribute Parser::parse_attribute(bool on_parameter) {
    auto take_name = [&]() {
        if (!at_identifier() && peek().kind != TokenKind::Keyword) {
            fail_here("expected an attribute name, found " + describe(peek()));
        }

        return std::string(advance().text);
    };
    auto unwrapped = [](const std::string &name) {
        // `__name__` has two underscores on each side
        bool wrapped = name.size() > 4 && name.starts_with("__") && name.ends_with("__");

        return wrapped ? name.substr(2, name.size() - 4) : name;
    };

    Attribute attr;
    attr.loc = peek().loc;
    attr.spelling = take_name();
    attr.name = unwrapped(attr.spelling);

    if (accept("::")) {
        std::string second = take_name();
        attr.prefix = attr.name;
        attr.spelling += "::" + second;
        attr.name = unwrapped(second);
    }

    if (attr.spelling == "vector") {
        fatal(attr.loc, "a vector type is written with its lane count after the lane type, as in 'typedef float<4> "
                        "Vec4;' or 'float<4> v;', not with [[vector(n)]] (spec 7.11)");
    }

    if (attr.spelling == "exact" && !on_parameter) {
        fatal(attr.loc, "'[[exact]]' goes before a parameter's type and its other specifiers, as in 'bool same([[exact]] "
                        "int a, [[exact]] int b)' (spec 7.13)");
    }

    // A C compiler ignores an unknown attribute with a warning, so a misspelled [[tset]] would be silent.
    if (attr.prefix.empty() && !is_cove_attribute(attr) && !contains(C23_ATTRIBUTES, attr.name)) {
        error(attr.loc, "unknown attribute '" + attr.spelling + "': Cove's are export, discardable, inline, test, bench "
                        "and exact, C23's deprecated, fallthrough, maybe_unused, nodiscard, noreturn, unsequenced and "
                        "reproducible; a compiler's own takes its prefix, as gnu::cold does (spec 7.1)");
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

        _pos = pieces->back().end;
        expect(")", "to close the attribute's arguments");
    }

    return attr;
}

} // namespace cove
