// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "lex/lexer.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <string>

#include "lex/words.h"
#include "support/diag.h"

namespace cove {

namespace {

/**
 * C23 keywords (6.4.1) but those the supported C leaves out (UNSUPPORTED_WORDS), GCC's `__int128`, and the Cove
 * keywords of spec 7.1, `atomic`, `bitint` and `complex` among them, which stand for C's `_Atomic`, `_BitInt` and
 * `_Complex`.
 */
constexpr auto KEYWORDS = std::to_array<std::string_view>({
    "alignas",        "alignof",        "auto",           "bool",           "break",          "case",
    "char",           "const",          "constexpr",      "continue",       "default",        "do",
    "double",         "else",           "enum",           "extern",         "false",          "float",
    "for",            "goto",           "if",             "inline",         "int",            "long",
    "nullptr",        "restrict",       "return",         "short",          "signed",         "sizeof",
    "static",         "static_assert",  "struct",         "switch",         "thread_local",   "true",
    "typedef",        "typeof",         "typeof_unqual",  "union",          "unsigned",       "void",
    "volatile",       "while",          "atomic",         "bitint",         "complex",        "import",
    "impl",           "trait",          "compose",        "self",           "Self",           "__int128",
    "int128_t",       "uint128_t",      "defer",          "export",
});

static_assert(names_exactly(WordKind::Keyword, KEYWORDS), "every keyword needs its entry in WORDS (src/lex/words.h)");

/** A word the supported C leaves out (spec 7.1): its message's index in UNSUPPORTED_MESSAGES, and the form to write. */
struct UnsupportedWord {
    std::string_view word;
    uint8_t message;
    std::string_view form;
};

/** The messages after `'<word>' ` for UNSUPPORTED_WORDS, `%s` standing for the form to write. */
constexpr auto UNSUPPORTED_MESSAGES = std::to_array<std::string_view>({
    "is C11's spelling, which Cove does not take: write '%s' (spec 7.1)",
    "is GCC's spelling, which Cove does not take: write '%s' (spec 7.1)",
    "is not Cove: write the attribute '[[noreturn]]' (spec 7.1)",
    "is not Cove: it changes nothing a compiler does today, and Cove takes the address of an object for '.' and method "
    "calls; delete it (spec 7.1)",
    "is not Cove: the type it selects on is known where it is written; call the function for that type, or a generic "
    "function, as 'max<T>(…)' (spec 7.1, 8)",
    "is not Cove, and no C compiler implements it: use a 'complex' type (spec 7.1)",
    "is not Cove: Cove does not model the decimal floating types, which clang lacks; a C header may still declare "
    "them (spec 7.1)",
    "is not Cove: write the attribute as C23 does, as '[[gnu::cold]]' for '__attribute__((cold))' (spec 7.1)",
    "is not Cove, and has no Cove form (spec 7.1)",
    "is not Cove: it only quiets warnings about GNU forms, which Cove does not take; delete it (spec 7.1)",
    "is not Cove: write 'creal' or 'cimag' of complex.h (spec 7.1)",
    "is not Cove, and has no Cove form: a label's scope is its function (spec 7.1)",
    "is not Cove, and has no Cove form: put the assembly in an 'inline' function of a C header, brought in with "
    "'import c' (spec 7.1)",
    "is not Cove: write a '#pragma' line (spec 7.1)",
    "is C's spelling, which Cove does not take: write '%s' (spec 7.1)",
});

/** The words of C and GCC that the supported C leaves out, each with its message (spec 7.1). */
constexpr auto UNSUPPORTED_WORDS = std::to_array<UnsupportedWord>({
    {"_Bool", 0, "bool"}, {"_Alignas", 0, "alignas"}, {"_Alignof", 0, "alignof"},
    {"_Static_assert", 0, "static_assert"}, {"_Thread_local", 0, "thread_local"}, {"__typeof__", 1, "typeof"},
    {"__typeof", 1, "typeof"}, {"__auto_type", 1, "auto"}, {"__alignof__", 1, "alignof"}, {"__alignof", 1, "alignof"},
    {"__inline__", 1, "inline"}, {"__inline", 1, "inline"}, {"__restrict__", 1, "restrict"},
    {"__restrict", 1, "restrict"}, {"__const__", 1, "const"}, {"__const", 1, "const"}, {"__volatile__", 1, "volatile"},
    {"__volatile", 1, "volatile"}, {"__signed__", 1, "signed"}, {"__signed", 1, "signed"},
    {"__thread", 1, "thread_local"}, {"__int128_t", 1, "int128_t"}, {"__uint128_t", 1, "uint128_t"},
    {"__FUNCTION__", 1, "__func__"}, {"__PRETTY_FUNCTION__", 1, "__func__"}, {"_Noreturn", 2, ""}, {"register", 3, ""},
    {"_Generic", 4, ""}, {"_Imaginary", 5, ""}, {"_Decimal32", 6, ""}, {"_Decimal64", 6, ""}, {"_Decimal128", 6, ""},
    {"__attribute__", 7, ""}, {"__attribute", 7, ""}, {"__declspec", 8, ""}, {"__extension__", 9, ""},
    {"__real__", 10, ""}, {"__real", 10, ""}, {"__imag__", 10, ""}, {"__imag", 10, ""}, {"__label__", 11, ""},
    {"__typeof_unqual__", 1, "typeof_unqual"}, {"__typeof_unqual", 1, "typeof_unqual"}, {"__complex__", 1, "complex"},
    {"__complex", 1, "complex"}, {"__asm__", 12, ""}, {"__asm", 12, ""}, {"_Pragma", 13, ""},
    {"_Atomic", 14, "atomic"}, {"_Complex", 14, "complex"}, {"_BitInt", 14, "bitint"},
});

/** Punctuators, longest first so the first match is the longest one. */
constexpr auto PUNCTUATORS = std::to_array<std::string_view>({
    "<<=", ">>=", "...", "->", "++", "--", "<<", ">>", "<=", ">=", "==", "!=", "&&", "||", "??", "?.",
    "+=",  "-=",  "*=",  "/=",  "%=", "&=", "|=", "^=", "::", "[",  "]",  "(",  ")",  "{",  "}",  ".",
    "&",   "*",   "+",   "-",   "~",  "!",  "/",  "%",  "<",  ">",  "^",  "|",  "?",  ":",  ";",  "=",
    ",",
});

bool is_digit(char c) {
    return c >= '0' && c <= '9';
}

/** True for the digits of an octal constant or escape sequence, `0` to `7`. */
bool is_octal_digit(char c) {
    return c >= '0' && c <= '7';
}

/** True for the digits of a binary constant, `0` and `1`. */
bool is_binary_digit(char c) {
    return c == '0' || c == '1';
}

/** True for the digits of a hexadecimal constant or escape sequence, in either case. */
bool is_hex_digit(char c) {
    return std::isxdigit(static_cast<unsigned char>(c)) != 0;
}

/** True for bytes that may start an identifier: a Cove name is ASCII (spec 7.1). */
bool is_ident_start(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

} // namespace

bool is_ident_char(char c) {
    return is_ident_start(c) || is_digit(c);
}

size_t punct_length(std::string_view text) {
    for (std::string_view punct : PUNCTUATORS) {
        if (text.starts_with(punct)) {
            return punct.size();
        }
    }

    return 0;
}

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

    // A run of bytes beyond ASCII, or a universal character name, is reported once and skipped (spec 7.1).
    while (static_cast<unsigned char>(peek()) >= 0x80 || (peek() == '\\' && (peek(1) == 'u' || peek(1) == 'U'))) {
        bool beyond = peek() != '\\';
        error(here(), beyond ? "a character beyond ASCII cannot stand outside a literal or a comment: a Cove name is "
                               "ASCII letters, digits and '_' (spec 7.1)"
                             : "a universal character name cannot be part of a Cove name: a Cove name is ASCII "
                               "letters, digits and '_' (spec 7.1)");
        advance(beyond ? 1 : 2);

        while (beyond ? static_cast<unsigned char>(peek()) >= 0x80 : is_hex_digit(peek())) {
            advance();
        }

        skip_trivia();
    }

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
        } else if (c == '\\' && peek(1) == '\n') {
            error(here(), "a backslash-newline is only for a preprocessor line: join the lines (spec 7.1)");
            advance(2);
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

        if (_text[_pos - 1] == '\\') {
            error(Loc{&_file, static_cast<uint32_t>(_pos - 1), _line, _col - 1},
                  "this comment ends in '\\', which C reads as going on to the next line and Cove does not: remove "
                  "the '\\' (spec 7.1)");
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
    advance();

    while (_pos < _text.size() && peek() != '\n') {
        char c = peek();

        if (c == '"' || c == '\'') {
            advance();

            while (_pos < _text.size() && peek() != c && peek() != '\n') {
                advance(peek() == '\\' ? 2 : 1);
            }

            // An unmatched quote ends at the line's end, as the directive does.
            if (peek() == c) {
                advance();
            }
        } else if (!skip_comment_or_continuation()) {
            advance();
        }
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

        if (peek() == '\\' && peek(1) == '\n') {
            error(here(), "a backslash-newline is only for a preprocessor line: join the lines (spec 7.1)");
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
    constexpr std::array<std::pair<std::string_view, std::string_view>, 5> DIGRAPHS = {
        {{"<:", "["}, {":>", "]"}, {"<%", "{"}, {"%>", "}"}, {"%:", "#"}}};

    // The lexer goes on with the token's first character, as the build stops after lexing (lex_module).
    for (auto [digraph, plain] : DIGRAPHS) {
        if (rest.starts_with(digraph)) {
            error(loc, "'" + std::string(digraph) + "' is a digraph, which Cove does not take: write '" +
                           std::string(plain) + "' (spec 7.1)");
        }
    }

    for (std::string_view punct : PUNCTUATORS) {
        // Most differ in the first character, which costs less to compare than a string.
        if (punct[0] != rest[0]) {
            continue;
        }

        // `?.` before a digit is `?` and a number, so `c?.5:1` keeps its C meaning (spec 4.4).
        if (punct == "?." && rest.size() > 2 && is_digit(rest[2])) {
            continue;
        }

        if (rest.starts_with(punct)) {
            advance(punct.size());

            return make(TokenKind::Punct, begin, loc);
        }
    }

    fatal(loc, std::string("unexpected character '") + peek() + "'");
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

/** The word of a directive at `begin`: its letters, digits and `_`. */
std::string_view word_at(std::string_view directive, size_t begin) {
    size_t end = begin;

    while (end < directive.size() && (std::isalnum(static_cast<unsigned char>(directive[end])) != 0 ||
                                      directive[end] == '_')) {
        end++;
    }

    return directive.substr(begin, end - begin);
}

/**
 * The error for a preprocessor line that a Cove file may not hold, else "" (spec 2.4, 7.1): any line but a
 * conditional, `#error`, `#warning` and a `#pragma` other than `push_macro` and `pop_macro`.
 */
std::string directive_error(std::string_view directive) {
    std::string word = directive_name(directive);
    std::string_view next = word_at(directive, after_gap(directive, after_gap(directive, 1) + word.size()));
    std::string line = "'#" + word + "' cannot be used in a Cove file";

    if (word == "pragma" && (next == "push_macro" || next == "pop_macro")) {
        return "'#pragma " + std::string(next) + "' cannot be used in a Cove file: a Cove file defines no macros; "
               "change a header's macro in a C header of your own, brought in with 'import c' (spec 2.4)";
    }

    if (is_conditional_directive(directive) || word == "error" || word == "warning" || word == "pragma") {
        return "";
    }

    if (word == "define") {
        return line + ": use 'constexpr' or an 'enum' for a constant, an 'inline' function or a generic for a "
                      "function-like macro, a 'typedef' for a type, a '-D' flag in 'cflags' for a configuration macro "
                      "such as '_GNU_SOURCE', or a C header brought in with 'import c' for a macro that has to stay a "
                      "macro (spec 2.4)";
    }

    if (word == "undef") {
        return line + ": a Cove file defines no macros; change a header's macro in a C header of your own, brought in "
                      "with 'import c' (spec 2.4)";
    }

    if (word.starts_with("include")) {
        return line + ": bring in a module with 'import name;' and a C header with 'import c \"header.h\";' at the "
                      "top of the file; put an include that depends on a condition, as under '#ifdef _WIN32' or "
                      "'__has_include', in a C header of your own and import that (spec 2.4)";
    }

    if (word == "line") {
        return line + ": Cove writes the generated C's '#line' directives itself, which map it to the Cove lines "
                      "(spec 7.4)";
    }

    if (word == "embed") {
        return line + ": put the array in a C header of your own and import it with 'import c' (spec 2.4)";
    }

    return "'#" + word + "' is not a preprocessor line Cove reads: a Cove file holds '#if', '#ifdef', '#ifndef', "
           "'#elif', '#elifdef', '#elifndef', '#else', '#endif', '#error', '#warning' and '#pragma' lines only (spec "
           "2.4)";
}

/** True for `text` with a `0x` or `0X` prefix. */
bool hexadecimal(std::string_view text) {
    return text.size() > 1 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X');
}

/**
 * The end of the run of digits of `text` that starts at `at`, each one a `digit`, with a `'` only between two of them
 * (C23 6.4.4.2); `at` when no digit stands there. No suffix or exponent letter can continue a run, so the longest run
 * is the only one a constant can end or go on after.
 */
size_t digits_end(std::string_view text, size_t at, bool (*digit)(char)) {
    auto digit_at = [&](size_t i) { return i < text.size() && digit(text[i]); };

    while (digit_at(at)) {
        at += text.substr(at + 1, 1) == "'" && digit_at(at + 2) ? 2 : 1;  // a `'` and the digit after it, or a digit
    }

    return at;
}

/**
 * True for C23 6.4.4.2's integer suffixes, `suffix` being the text after the digits: none, `u` in either case, a size
 * (`ll`, `l` or `wb`, all of one case), or `u` and a size in either order.
 */
bool integer_suffix(std::string_view suffix) {
    constexpr auto SIZES = std::to_array<std::string_view>({"ll", "LL", "wb", "WB", "l", "L"});  // `ll` before `l`
    auto is_unsigned = [](std::string_view s) { return s == "u" || s == "U"; };
    bool unsigned_first = is_unsigned(suffix.substr(0, 1));
    std::string_view rest = suffix.substr(unsigned_first ? 1 : 0);

    for (std::string_view size : SIZES) {
        if (rest.starts_with(size)) {
            std::string_view after = rest.substr(size.size());

            return after.empty() || (!unsigned_first && is_unsigned(after));
        }
    }

    return rest.empty();
}

/**
 * True for C23 6.4.4.2's integer constants, `text` being a number token: decimal, octal, `0x` hexadecimal and `0b`
 * binary digits, `'` between two, then a suffix of `u` and `l`, `ll` (one case) or `wb`, in either case. A leading
 * `0` without `x` or `b` makes the constant octal, the `0` being its first digit.
 */
bool integer_constant(std::string_view text) {
    bool binary = text.size() > 1 && text[0] == '0' && (text[1] == 'b' || text[1] == 'B');
    size_t start = hexadecimal(text) || binary ? 2 : 0;  // past the prefix `0x` or `0b`
    bool (*digit)(char) = hexadecimal(text) ? is_hex_digit
                          : binary          ? is_binary_digit
                          : text[0] == '0'  ? is_octal_digit
                                            : is_digit;
    size_t end = digits_end(text, start, digit);

    return end > start && integer_suffix(text.substr(end));
}

/**
 * True for C23 6.4.4.3's floating constants, `text` being a number token: decimal digits with a `.` or an `e`
 * exponent, or hexadecimal ones with a `p` exponent, `'` between two digits, then `f` or `l` in either case. An
 * exponent has decimal digits after an optional sign; a constant of either base needs a digit before or after `.`.
 */
bool floating_constant(std::string_view text) {
    bool hex = hexadecimal(text);
    bool (*digit)(char) = hex ? is_hex_digit : is_digit;
    size_t start = hex ? 2 : 0;  // past the prefix `0x`
    size_t whole = digits_end(text, start, digit);
    bool point = text.substr(whole, 1) == ".";
    size_t fraction = whole + (point ? 1 : 0);
    size_t end = digits_end(text, fraction, digit);
    bool significand = whole > start || end > fraction;
    bool exponent = text.substr(end, 1).find_first_of(hex ? "pP" : "eE") == 0;

    if (exponent) {
        size_t sign = text.substr(end + 1, 1).find_first_of("+-") == 0 ? end + 2 : end + 1;
        end = digits_end(text, sign, is_digit);

        if (end == sign) {
            return false;
        }
    }

    std::string_view suffix = text.substr(end);
    bool form = significand && (hex ? exponent : point || exponent);

    return form && (suffix.empty() || (suffix.size() == 1 && suffix.find_first_of("fFlL") == 0));
}

/** The most digits an octal escape sequence has (C23 6.4.4.5). */
constexpr size_t OCTAL_ESCAPE_DIGITS = 3;

/** The digits a universal character name has after `\u`, and after `\U` (C23 6.4.3). */
constexpr size_t SHORT_NAME_DIGITS = 4;
constexpr size_t LONG_NAME_DIGITS = 8;

/**
 * True if `body`, the text between a character constant's quotes, never empty, is one character: a byte other than
 * `\`, or `\` and one of C23's escape sequences (6.4.4.5): up to three octal digits, `x` and hexadecimal digits, `u`
 * and four hexadecimal digits, `U` and eight, or one other byte.
 */
bool one_character(std::string_view body) {
    if (body[0] != '\\') {
        return body.size() == 1;
    }

    std::string_view escape = body.substr(1);  // after the backslash

    if (escape.size() <= 1) {
        return escape.size() == 1;
    }

    std::string_view digits = escape.substr(1);

    if (escape[0] == 'x') {
        return std::ranges::all_of(digits, is_hex_digit);
    }

    if (escape[0] == 'u' || escape[0] == 'U') {
        size_t count = escape[0] == 'u' ? SHORT_NAME_DIGITS : LONG_NAME_DIGITS;

        return digits.size() == count && std::ranges::all_of(digits, is_hex_digit);
    }

    return escape.size() <= OCTAL_ESCAPE_DIGITS && std::ranges::all_of(escape, is_octal_digit);
}

/**
 * True if the character constant `text` holds several characters (spec 7.1): bytes or escape sequences of a plain or
 * `u8` constant, UTF-8 sequences or escape sequences of another prefixed one.
 */
bool several_characters(std::string text) {
    if (!text.starts_with('\'') && !text.starts_with("u8")) {
        std::erase_if(text, [](unsigned char c) { return (c & 0xC0) == 0x80; });  // a UTF-8 sequence counts once
    }

    size_t open = text.find('\'');
    std::string_view body = std::string_view(text).substr(open + 1, text.size() - open - 2);

    return !body.empty() && !one_character(body);
}

/**
 * True if `text` holds a universal character name beyond ASCII, which UTF-8 encodes in several code units: a `\u`
 * not followed by `00` and an octal digit, or a `\U` not followed by `000000` and an octal digit, those two prefixes
 * spelling the names below U+0080.
 */
bool beyond_ascii(std::string_view text) {
    for (size_t at = text.find('\\'); at != std::string_view::npos; at = text.find('\\', at + 1)) {
        std::string_view rest = text.substr(at + 1);

        for (std::string_view ascii : {"u00", "U000000"}) {  // below U+0080: these and an octal digit
            bool below = rest.starts_with(ascii) && rest.size() > ascii.size() && is_octal_digit(rest[ascii.size()]);

            if (rest.starts_with(ascii[0]) && !below) {
                return true;
            }
        }
    }

    return false;
}

/**
 * True if the character constant `text` holds a universal character name of too few digits, a `\u` with fewer than
 * four hexadecimal digits or a `\U` with fewer than eight (C23 6.4.3). The search goes on two bytes past each
 * backslash, so the escaped byte of `\\` is never read as one.
 */
bool short_universal_name(std::string_view text) {
    for (size_t at = text.find('\\'); at != std::string_view::npos; at = text.find('\\', at + 2)) {
        char letter = text[at + 1];  // a token never ends in a backslash: the closing `'` follows
        size_t count = letter == 'u' ? SHORT_NAME_DIGITS : letter == 'U' ? LONG_NAME_DIGITS : 0;
        std::string_view digits = text.substr(at + 2, count);  // a short name's run into the closing `'`

        if (digits.size() < count || !std::ranges::all_of(digits, is_hex_digit)) {
            return true;
        }
    }

    return false;
}

/** The error for a literal token that the supported C leaves out, else "" (spec 2.4, 7.1). */
std::string literal_error(const Token &token) {
    std::string text(token.text);

    // C joins a backslash-newline's lines before anything else (C23 5.1.1.2); `lex_quoted` has reported it.
    for (size_t at = text.find("\\\n"); at != std::string::npos; at = text.find("\\\n", at)) {
        text.erase(at, 2);
    }

    if (token.kind == TokenKind::Number) {
        bool floating = is_floating_constant(text);

        if (floating ? floating_constant(text) : integer_constant(text)) {
            return "";
        }

        return floating ? "'" + text + "' is not a floating constant Cove reads: decimal digits with an optional 'e' "
                                       "exponent, or hexadecimal ones with a 'p' exponent, then 'f' or 'l' in either "
                                       "case; for '_Float16', '__float128' or a complex value write a cast, as "
                                       "'(_Float16)1.0' (spec 7.1)"
                        : "'" + text + "' is not an integer constant Cove reads: the digits of its base, then a suffix "
                                       "'u', 'l', 'll', 'wb' or 'uwb' in either case (spec 7.1)";
    }

    if (token.kind == TokenKind::CharLiteral && short_universal_name(text)) {
        return "'" + text + "' has a universal character name of too few digits: write 4 hexadecimal digits after "
                            "'\\u' and 8 after '\\U' (spec 7.1)";
    }

    // C23 6.4.4.5: a `u8` character constant holds one UTF-8 code unit.
    if (token.kind == TokenKind::CharLiteral && text.starts_with("u8") &&
        (several_characters(text) || beyond_ascii(text))) {
        return "'" + text + "' needs several UTF-8 code units, and a 'u8' character constant holds one: write 'U'é'', "
                            "or a string for its UTF-8 (spec 7.1)";
    }

    if (token.kind == TokenKind::CharLiteral && several_characters(text)) {
        return "'" + text + "' holds several characters, whose value C leaves to the implementation: write one "
                            "character, a string, or 'U'é'' for a character beyond ASCII (spec 7.1)";
    }

    return "";
}

} // namespace

std::string unsupported_word_error(std::string_view word) {
    for (const UnsupportedWord &unsupported : UNSUPPORTED_WORDS) {
        if (unsupported.word == word) {
            std::string message(UNSUPPORTED_MESSAGES.at(unsupported.message));
            size_t form = message.find("%s");

            if (form != std::string::npos) {
                message.replace(form, 2, unsupported.form);
            }

            return "'" + std::string(word) + "' " + message;
        }
    }

    return "";
}

std::string directive_name(std::string_view directive) {
    return std::string(word_at(directive, after_gap(directive, 1)));
}

bool is_floating_constant(std::string_view text) {
    return text.find_first_of(hexadecimal(text) ? ".pP" : ".eE") != std::string_view::npos;
}

bool report_unsupported_tokens(const std::vector<Token> &tokens) {
    bool ok = true;

    for (size_t i = 0; i < tokens.size(); i++) {
        const Token &token = tokens[i];
        bool word = token.kind == TokenKind::Identifier || token.kind == TokenKind::Keyword;
        // A word next to `::` is a module's name or part of an attribute's, as C23's `[[__gnu__::__const__]]`.
        bool qualified = (i > 0 && tokens[i - 1].is("::")) || (i + 1 < tokens.size() && tokens[i + 1].is("::"));
        std::string message = token.kind == TokenKind::Directive ? directive_error(token.text)
                              : word                             ? (qualified ? "" : unsupported_word_error(token.text))
                                                                 : literal_error(token);

        if (!message.empty()) {
            error(token.loc, message);
            ok = false;
        }
    }

    return ok;
}

bool is_conditional_directive(std::string_view directive) {
    constexpr std::array<std::string_view, 8> CONDITIONALS = {"if",      "ifdef",   "ifndef", "elif",
                                                              "elifdef", "elifndef", "else",  "endif"};

    return std::ranges::find(CONDITIONALS, directive_name(directive)) != CONDITIONALS.end();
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
