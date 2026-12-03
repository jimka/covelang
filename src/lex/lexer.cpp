// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "lex/lexer.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <string>

#include "support/diag.h"

namespace cove {

namespace {

/** C23 keywords (6.4.1), GCC's `__int128`, and the Cove keywords of spec 7.1. */
constexpr auto KEYWORDS = std::to_array<std::string_view>({
    "alignas",        "alignof",        "auto",           "bool",           "break",          "case",
    "char",           "const",          "constexpr",      "continue",       "default",        "do",
    "double",         "else",           "enum",           "extern",         "false",          "float",
    "for",            "goto",           "if",             "inline",         "int",            "long",
    "nullptr",        "register",       "restrict",       "return",         "short",          "signed",
    "sizeof",         "static",         "static_assert",  "struct",         "switch",         "thread_local",
    "true",           "typedef",        "typeof",         "typeof_unqual",  "union",          "unsigned",
    "void",           "volatile",       "while",          "_Alignas",       "_Alignof",       "_Atomic",
    "_BitInt",        "_Bool",          "_Complex",       "_Decimal128",    "_Decimal32",     "_Decimal64",
    "_Generic",       "_Imaginary",     "_Noreturn",      "_Static_assert", "_Thread_local",  "import",
    "impl",           "trait",          "compose",        "self",           "Self",           "__int128",
    "int128_t",       "uint128_t",      "defer",
});

/** Punctuators, longest first so the first match is the longest one. Digraphs are not supported yet. */
constexpr auto PUNCTUATORS = std::to_array<std::string_view>({
    "<<=", ">>=", "...", "->", "++", "--", "<<", ">>", "<=", ">=", "==", "!=", "&&", "||", "??", "?.",
    "+=",  "-=",  "*=",  "/=",  "%=", "&=", "|=", "^=", "::", "[",  "]",  "(",  ")",  "{",  "}",  ".",
    "&",   "*",   "+",   "-",   "~",  "!",  "/",  "%",  "<",  ">",  "^",  "|",  "?",  ":",  ";",  "=",
    ",",
});

bool is_digit(char c) {
    return c >= '0' && c <= '9';
}

/** True for bytes that may start an identifier. Bytes >= 0x80 are accepted so UTF-8 identifiers lex (C23 6.4.2). */
bool is_ident_start(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || static_cast<unsigned char>(c) >= 0x80;
}

bool is_ident_char(char c) {
    return is_ident_start(c) || is_digit(c);
}

} // namespace

bool is_keyword(std::string_view word) {
    return contains(KEYWORDS, word);
}

std::span<const std::string_view> keywords() {
    return KEYWORDS;
}

Lexer::Lexer(const SourceFile &file, uint32_t start_offset, LexRecords *records)
    : _file(file), _text(file.text), _records(records) {
    advance(start_offset);

    // An interpreter line, `#!/usr/bin/env -S cove run`, is skipped to its newline, which keeps the line count
    // (spec 2.1).
    if (_pos == 0 && _text.starts_with("#!")) {
        advance(std::min(_text.find('\n'), _text.size()));
    }

    size_t line_begin = _text.rfind('\n', _pos == 0 ? 0 : _pos - 1);
    line_begin = line_begin == std::string_view::npos || _pos == 0 ? 0 : line_begin + 1;
    _at_line_start = _text.substr(line_begin, _pos - line_begin).find_first_not_of(" \t\f\v") == std::string_view::npos;
}

Token Lexer::next() {
    skip_trivia();

    if (_pos >= _text.size()) {
        return make(TokenKind::Eof, _pos, here());
    }

    char c = peek();
    bool line_start = _at_line_start;
    _at_line_start = false;

    if (c == '#') {
        if (!line_start) {
            fatal(here(), "stray '#' outside a preprocessor line");
        }

        return lex_directive();
    }

    if (is_digit(c) || (c == '.' && is_digit(peek(1)))) {
        return lex_number();
    }

    if (size_t prefix = string_prefix_length(); prefix > 0 || c == '"' || c == '\'') {
        return lex_quoted(prefix);
    }

    if (is_ident_start(c)) {
        return lex_identifier();
    }

    return lex_punct();
}

char Lexer::peek(size_t ahead) const {
    return _pos + ahead < _text.size() ? _text[_pos + ahead] : '\0';
}

void Lexer::advance(size_t count) {
    for (size_t i = 0; i < count && _pos < _text.size(); i++) {
        if (_text[_pos] == '\n') {
            _line++;
            _col = 1;
        } else {
            _col++;
        }

        _pos++;
    }
}

Loc Lexer::here() const {
    return Loc{&_file, static_cast<uint32_t>(_pos), _line, _col};
}

Token Lexer::make(TokenKind kind, size_t begin, const Loc &loc) const {
    return Token{kind, _text.substr(begin, _pos - begin), loc};
}

/** Skip whitespace, comments and backslash-newline continuations, tracking whether a new line has started. */
void Lexer::skip_trivia() {
    while (_pos < _text.size()) {
        char c = peek();

        if (c == '\n') {
            _at_line_start = true;
            advance();
        } else if (c == ' ' || c == '\t' || c == '\f' || c == '\v') {
            advance();
        } else if (!skip_comment_or_continuation()) {
            return;
        }
    }
}

/**
 * Skip one backslash-newline continuation, one `//` comment up to the newline, or one block comment, which `_records`
 * gains with whether only blanks stand before it and after it on its lines.
 *
 * @return false when none of them starts at the cursor.
 */
bool Lexer::skip_comment_or_continuation() {
    Loc start = here();
    bool line_comment = peek() == '/' && peek(1) == '/';

    if (peek() == '\\' && peek(1) == '\n') {
        advance(2);

        return true;
    }

    if (line_comment) {
        while (_pos < _text.size() && peek() != '\n') {
            advance();
        }
    } else if (peek() == '/' && peek(1) == '*') {
        skip_block_comment();
    } else {
        return false;
    }

    if (_records != nullptr) {
        size_t line_end = std::min(_text.find('\n', _pos), _text.size());
        Comment comment{{start.line, start.col, _line, _col}, line_comment, false, false};
        comment.alone_before = blank_between(start.offset - (start.col - 1), start.offset);
        comment.alone_after = blank_between(_pos, line_end);
        _records->comments.push_back(comment);
    }

    return true;
}

/** True if only blanks stand between offsets `from` and `to` of the text. */
bool Lexer::blank_between(size_t from, size_t to) const {
    return _text.substr(from, to - from).find_first_not_of(" \t\f\v") == std::string_view::npos;
}

void Lexer::skip_block_comment() {
    Loc start = here();
    advance(2);

    while (_pos < _text.size() && !(peek() == '*' && peek(1) == '/')) {
        advance();
    }

    if (_pos >= _text.size()) {
        fatal(start, "unterminated comment");
    }

    advance(2);
}

/**
 * Lex a preprocessor line as one token.
 *
 * Continuations, quoted strings and block comments are stepped over so that a newline inside them does not end the
 * directive early. The token's text excludes the final newline.
 */
Token Lexer::lex_directive() {
    Loc loc = here();
    size_t begin = _pos;
    int words = 0;  // identifiers read since `#` with only blanks and comments between: its own name, then the next
    Loc name;
    advance();

    while (_pos < _text.size() && peek() != '\n') {
        char c = peek();
        bool word = words < 2 && is_ident_start(c);

        if (word) {
            name = words++ == 1 ? here() : name;

            while (is_ident_char(peek())) {
                advance();
            }
        } else if (c == '"' || c == '\'') {
            words = 2;
            advance();

            while (_pos < _text.size() && peek() != c && peek() != '\n') {
                advance(peek() == '\\' ? 2 : 1);
            }

            // An unmatched quote ends at the line's end, as the directive does.
            if (peek() == c) {
                advance();
            }
        } else if (!skip_comment_or_continuation()) {
            words = c == ' ' || c == '\t' ? words : 2;
            advance();
        }
    }

    if (_records != nullptr) {
        _records->directive_names.push_back(name);
    }

    size_t end = _pos;

    while (end > begin && (_text[end - 1] == ' ' || _text[end - 1] == '\t')) {
        end--;
    }

    return Token{TokenKind::Directive, _text.substr(begin, end - begin), loc};
}

/** Lex a preprocessing number (C23 6.4.8): digits, letters, `.`, digit separators and signed exponents. */
Token Lexer::lex_number() {
    Loc loc = here();
    size_t begin = _pos;

    while (_pos < _text.size()) {
        char c = peek();
        bool signed_exponent = (c == 'e' || c == 'E' || c == 'p' || c == 'P') && (peek(1) == '+' || peek(1) == '-');

        if (signed_exponent) {
            advance(2);
        } else if (is_ident_char(c) || c == '.' || (c == '\'' && is_ident_char(peek(1)))) {
            advance();
        } else {
            break;
        }
    }

    return make(TokenKind::Number, begin, loc);
}

/** Length of an encoding prefix (`u8`, `u`, `U`, `L`) directly followed by a quote, or 0. */
size_t Lexer::string_prefix_length() const {
    auto quote_at = [&](size_t i) { return peek(i) == '"' || peek(i) == '\''; };

    if (peek() == 'u' && peek(1) == '8' && quote_at(2)) {
        return 2;
    }

    if ((peek() == 'u' || peek() == 'U' || peek() == 'L') && quote_at(1)) {
        return 1;
    }

    return 0;
}

/** Lex a character or string literal, keeping its spelling (prefix, quotes and escapes) verbatim. */
Token Lexer::lex_quoted(size_t prefix_length) {
    Loc loc = here();
    size_t begin = _pos;
    advance(prefix_length);

    char quote = peek();
    advance();

    while (peek() != quote) {
        if (_pos >= _text.size() || peek() == '\n') {
            fatal(loc, quote == '"' ? "unterminated string literal" : "unterminated character literal");
        }

        advance(peek() == '\\' ? 2 : 1);
    }

    advance();

    return make(quote == '"' ? TokenKind::StringLiteral : TokenKind::CharLiteral, begin, loc);
}

Token Lexer::lex_identifier() {
    Loc loc = here();
    size_t begin = _pos;

    while (is_ident_char(peek())) {
        advance();
    }

    Token token = make(TokenKind::Identifier, begin, loc);

    if (is_keyword(token.text)) {
        token.kind = TokenKind::Keyword;
    }

    return token;
}

Token Lexer::lex_punct() {
    Loc loc = here();
    size_t begin = _pos;
    std::string_view rest = _text.substr(_pos);

    for (std::string_view punct : PUNCTUATORS) {
        // `?.` before a digit is `?` and a number, so `c?.5:1` keeps its C meaning (spec 4.4).
        if (punct == "?." && rest.size() > 2 && is_digit(rest[2])) {
            continue;
        }

        if (rest.substr(0, punct.size()) == punct) {
            advance(punct.size());

            return make(TokenKind::Punct, begin, loc);
        }
    }

    fatal(loc, std::string("unexpected character '") + peek() + "'");
}

bool is_include_directive(std::string_view directive) {
    return directive_name(directive) == "include";
}

namespace {

/**
 * The offset of the first byte at or after `at` in a directive that is not a blank, a backslash-newline or a block
 * comment, which C reads as a space (C23 5.1.1.2).
 */
size_t after_gap(std::string_view directive, size_t at) {
    while (at < directive.size()) {
        if (directive[at] == ' ' || directive[at] == '\t') {
            at++;
        } else if (directive.substr(at, 2) == "\\\n") {
            at += 2;
        } else if (directive.substr(at, 2) == "/*") {
            at = std::min(directive.find("*/", at + 2), directive.size() - 2) + 2;
        } else {
            break;
        }
    }

    return at;
}

/** The word of a directive at `begin`: its letters, or with `identifier` its letters, digits and `_`. */
std::string_view word_at(std::string_view directive, size_t begin, bool identifier) {
    size_t end = begin;
    auto part = [identifier](unsigned char c) {
        return std::isalpha(c) != 0 || (identifier && (std::isdigit(c) != 0 || c == '_'));
    };

    while (end < directive.size() && part(static_cast<unsigned char>(directive[end]))) {
        end++;
    }

    return directive.substr(begin, end - begin);
}

} // namespace

std::string directive_name(std::string_view directive) {
    return std::string(word_at(directive, after_gap(directive, 1), false));
}

std::string macro_name(std::string_view directive) {
    size_t begin = after_gap(directive, 1);
    size_t name = after_gap(directive, begin + word_at(directive, begin, false).size());

    return std::string(word_at(directive, name, true));
}

bool is_conditional_directive(std::string_view directive) {
    constexpr std::array<std::string_view, 8> CONDITIONALS = {"if",      "ifdef",   "ifndef", "elif",
                                                              "elifdef", "elifndef", "else",  "endif"};

    return std::ranges::find(CONDITIONALS, directive_name(directive)) != CONDITIONALS.end();
}

bool includes_cove_file(std::string_view directive) {
    return is_include_directive(directive) &&
           (directive.find(".cove\"") != std::string_view::npos || directive.find(".cove>") != std::string_view::npos);
}

void check_declared_name(std::string_view name, const Loc &loc) {
    if (name.find("__") != std::string_view::npos) {
        error(loc, "identifier '" + std::string(name) + "' contains '__', which Cove reserves for mangled symbol "
                   "names (spec 3.6)");
    }
}

std::vector<Token> tokenize(const SourceFile &file, uint32_t start_offset, LexRecords *records) {
    Lexer lexer(file, start_offset, records);
    std::vector<Token> tokens;

    while (true) {
        tokens.push_back(lexer.next());

        if (tokens.back().kind == TokenKind::Eof) {
            return tokens;
        }
    }
}

} // namespace cove
