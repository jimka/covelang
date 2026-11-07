#include "lex/lexer.h"

#include <algorithm>
#include <array>
#include <string>

#include "support/diag.h"

namespace cove {

namespace {

/** C23 keywords (6.4.1) plus the Cove keywords of spec 7.1. */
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
    "impl",           "trait",          "compose",        "self",           "Self",
});

/** Punctuators, longest first so the first match is the longest one. Digraphs are not supported yet. */
constexpr auto PUNCTUATORS = std::to_array<std::string_view>({
    "<<=", ">>=", "...", "->", "++", "--", "<<", ">>", "<=", ">=", "==", "!=", "&&", "||",
    "+=",  "-=",  "*=",  "/=",  "%=", "&=", "|=", "^=", "::", "[",  "]",  "(",  ")",  "{",  "}",  ".",
    "&",   "*",   "+",   "-",   "~",  "!",  "/",  "%",  "<",  ">",  "^",  "|",  "?",  ":",  ";",  "=",
    ",",
});

/**
 * Standard predefined identifiers and macros that contain `__`.
 *
 * Cove identifiers may not contain `__` (spec 3.6), but these come from C itself and must stay usable.
 */
constexpr auto PREDEFINED_DOUBLE_UNDERSCORE = std::to_array<std::string_view>({
    "__func__",          "__FILE__",          "__LINE__",          "__DATE__",
    "__TIME__",          "__STDC__",          "__STDC_VERSION__",  "__STDC_HOSTED__",
    "__VA_ARGS__",       "__VA_OPT__",        "__has_include",     "__has_c_attribute",
    "__has_embed",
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

template <size_t N>
bool contains(const std::array<std::string_view, N> &list, std::string_view word) {
    return std::find(list.begin(), list.end(), word) != list.end();
}

} // namespace

bool is_keyword(std::string_view word) {
    return contains(KEYWORDS, word);
}

Lexer::Lexer(const SourceFile &file, uint32_t start_offset) : _file(file), _text(file.text) {
    advance(start_offset);

    size_t line_begin = _text.rfind('\n', _pos == 0 ? 0 : _pos - 1);
    line_begin = line_begin == std::string_view::npos || _pos == 0 ? 0 : line_begin + 1;
    _at_line_start = _text.substr(line_begin, _pos - line_begin).find_first_not_of(" \t\r\f\v") == std::string_view::npos;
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
        } else if (c == ' ' || c == '\t' || c == '\r' || c == '\f' || c == '\v') {
            advance();
        } else if (c == '\\' && (peek(1) == '\n' || (peek(1) == '\r' && peek(2) == '\n'))) {
            advance(peek(1) == '\n' ? 2 : 3);
        } else if (c == '/' && peek(1) == '/') {
            while (_pos < _text.size() && peek() != '\n') {
                advance();
            }
        } else if (c == '/' && peek(1) == '*') {
            skip_block_comment();
        } else {
            return;
        }
    }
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

    while (_pos < _text.size() && peek() != '\n') {
        char c = peek();

        if (c == '\\' && peek(1) == '\n') {
            advance(2);
        } else if (c == '/' && peek(1) == '*') {
            skip_block_comment();
        } else if (c == '/' && peek(1) == '/') {
            while (_pos < _text.size() && peek() != '\n') {
                advance();
            }
        } else if (c == '"' || c == '\'') {
            advance();

            while (_pos < _text.size() && peek() != c && peek() != '\n') {
                advance(peek() == '\\' ? 2 : 1);
            }

            advance();
        } else {
            advance();
        }
    }

    size_t end = _pos;

    while (end > begin && (_text[end - 1] == '\r' || _text[end - 1] == ' ' || _text[end - 1] == '\t')) {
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
    } else {
        check_identifier(token);
    }

    return token;
}

/** Report identifiers containing `__`, which spec 3.6 reserves for mangled symbols. */
void Lexer::check_identifier(const Token &token) const {
    if (token.text.find("__") == std::string_view::npos || contains(PREDEFINED_DOUBLE_UNDERSCORE, token.text)) {
        return;
    }

    error(token.loc, "identifier '" + std::string(token.text) + "' contains '__', which Cove reserves for mangled "
                     "symbol names (spec 3.6)");
}

Token Lexer::lex_punct() {
    Loc loc = here();
    size_t begin = _pos;
    std::string_view rest = _text.substr(_pos);

    for (std::string_view punct : PUNCTUATORS) {
        if (rest.substr(0, punct.size()) == punct) {
            advance(punct.size());

            return make(TokenKind::Punct, begin, loc);
        }
    }

    fatal(loc, std::string("unexpected character '") + peek() + "'");
}

std::vector<Token> tokenize(const SourceFile &file, uint32_t start_offset) {
    Lexer lexer(file, start_offset);
    std::vector<Token> tokens;

    while (true) {
        tokens.push_back(lexer.next());

        if (tokens.back().kind == TokenKind::Eof) {
            return tokens;
        }
    }
}

} // namespace cove
