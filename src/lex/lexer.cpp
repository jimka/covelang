// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "lex/lexer.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <regex>
#include <string>

#include "support/diag.h"

namespace cove {

namespace {

/**
 * C23 keywords (6.4.1) but those the supported C leaves out (UNSUPPORTED_WORDS), GCC's `__int128`, and the Cove
 * keywords of spec 7.1.
 */
constexpr auto KEYWORDS = std::to_array<std::string_view>({
    "alignas",        "alignof",        "auto",           "bool",           "break",          "case",
    "char",           "const",          "constexpr",      "continue",       "default",        "do",
    "double",         "else",           "enum",           "extern",         "false",          "float",
    "for",            "goto",           "if",             "inline",         "int",            "long",
    "nullptr",        "restrict",       "return",         "short",          "signed",         "sizeof",
    "static",         "static_assert",  "struct",         "switch",         "thread_local",   "true",
    "typedef",        "typeof",         "typeof_unqual",  "union",          "unsigned",       "void",
    "volatile",       "while",          "_Atomic",        "_BitInt",        "_Complex",       "import",
    "impl",           "trait",          "compose",        "self",           "Self",           "__int128",
    "int128_t",       "uint128_t",      "defer",          "export",
});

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
    "is not Cove, and no C compiler implements it: use a '_Complex' type (spec 7.1)",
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
    {"__asm__", 12, ""}, {"__asm", 12, ""}, {"_Pragma", 13, ""},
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

/** True for bytes that may start an identifier: a Cove name is ASCII (spec 7.1). */
bool is_ident_start(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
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

    // A run of bytes beyond ASCII, or a universal character name, is reported once and skipped (spec 7.1).
    while (static_cast<unsigned char>(peek()) >= 0x80 || (peek() == '\\' && (peek(1) == 'u' || peek(1) == 'U'))) {
        bool beyond = peek() != '\\';
        error(here(), beyond ? "a character beyond ASCII cannot stand outside a literal or a comment: a Cove name is "
                               "ASCII letters, digits and '_' (spec 7.1)"
                             : "a universal character name cannot be part of a Cove name: a Cove name is ASCII "
                               "letters, digits and '_' (spec 7.1)");
        advance(beyond ? 1 : 2);

        while (beyond ? static_cast<unsigned char>(peek()) >= 0x80 : std::isxdigit(peek()) != 0) {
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
 * C23 6.4.4.1's integer constants: decimal, octal, `0x` hexadecimal and `0b` binary digits, `'` between two, then a
 * suffix of `u` and `l`, `ll` (one case) or `wb`, in either case.
 */
const std::regex INTEGER_CONSTANT(R"(([1-9]('?[0-9])*|0('?[0-7])*|0[xX][0-9a-fA-F]('?[0-9a-fA-F])*|0[bB][01]('?[01])*))"
                                  R"(([uU]?(ll|LL|[lL]|wb|WB)?|(ll|LL|[lL]|wb|WB)[uU]))");

/**
 * C23 6.4.4.2's floating constants: decimal digits with a `.` or an `e` exponent, or hexadecimal ones with a `p`
 * exponent, `'` between two digits, then `f` or `l` in either case.
 */
const std::regex FLOATING_CONSTANT(R"((([0-9]('?[0-9])*)?\.[0-9]('?[0-9])*([eE][+-]?[0-9]('?[0-9])*)?|)"
                                   R"([0-9]('?[0-9])*(\.([eE][+-]?[0-9]('?[0-9])*)?|[eE][+-]?[0-9]('?[0-9])*)|)"
                                   R"(0[xX]([0-9a-fA-F]('?[0-9a-fA-F])*)?\.?([0-9a-fA-F]('?[0-9a-fA-F])*)?)"
                                   R"([pP][+-]?[0-9]('?[0-9])*)[fFlL]?)");

/** A character constant of one character, plain or prefixed, with C23's escape sequences (6.4.4.5). */
const std::regex ONE_CHARACTER(R"((u8|[uUL])?'(\\([0-7]{1,3}|x[0-9a-fA-F]+|u[0-9a-fA-F]{4}|U[0-9a-fA-F]{8}|.)|[^\\'])')");

/**
 * True if the character constant `text` holds several characters (spec 7.1): bytes or escape sequences of a plain or
 * `u8` constant, UTF-8 sequences or escape sequences of another prefixed one.
 */
bool several_characters(std::string text) {
    if (!text.starts_with('\'') && !text.starts_with("u8")) {
        std::erase_if(text, [](unsigned char c) { return (c & 0xC0) == 0x80; });  // a UTF-8 sequence counts once
    }

    return text.size() > text.find('\'') + 2 && !std::regex_match(text, ONE_CHARACTER);
}

/** A universal character name beyond ASCII, which UTF-8 encodes in several code units. */
const std::regex BEYOND_ASCII(R"(\\(u(?!00[0-7])|U(?!000000[0-7])))");

/** The error for a literal token that the supported C leaves out, else "" (spec 2.4, 7.1). */
std::string literal_error(const Token &token) {
    std::string text(token.text);

    if (token.kind == TokenKind::Number) {
        bool floating = is_floating_constant(text);

        if (std::regex_match(text, floating ? FLOATING_CONSTANT : INTEGER_CONSTANT)) {
            return "";
        }

        return floating ? "'" + text + "' is not a floating constant Cove reads: decimal digits with an optional 'e' "
                                       "exponent, or hexadecimal ones with a 'p' exponent, then 'f' or 'l' in either "
                                       "case; for '_Float16', '__float128' or a complex value write a cast, as "
                                       "'(_Float16)1.0' (spec 7.1)"
                        : "'" + text + "' is not an integer constant Cove reads: the digits of its base, then a suffix "
                                       "'u', 'l', 'll', 'wb' or 'uwb' in either case (spec 7.1)";
    }

    // C23 6.4.4.5: a `u8` character constant holds one UTF-8 code unit.
    if (token.kind == TokenKind::CharLiteral && text.starts_with("u8") &&
        (several_characters(text) || std::regex_search(text, BEYOND_ASCII))) {
        return "'" + text + "' needs several UTF-8 code units, and a 'u8' character constant holds one: write 'U'é'', "
                            "or a string for its UTF-8 (spec 7.1)";
    }

    if (token.kind == TokenKind::CharLiteral && several_characters(text)) {
        return "'" + text + "' holds several characters, whose value C leaves to the implementation: write one "
                            "character, a string, or 'U'é'' for a character beyond ASCII (spec 7.1)";
    }

    return "";
}

/** The error for a word that the supported C leaves out, else "" (UNSUPPORTED_WORDS). */
std::string word_error(std::string_view word) {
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

} // namespace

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
                              : word                             ? (qualified ? "" : word_error(token.text))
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
