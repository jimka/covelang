// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

#include "support/source.h"

namespace cove {

enum class TokenKind : uint8_t {
    Eof,
    Identifier,
    Keyword,
    Number,
    CharLiteral,
    StringLiteral,
    Punct,
    /** A whole preprocessor line, `#` through the end of the (possibly continued) line. Passed through verbatim. */
    Directive,
};

/** One token. `text` views the source file's text. */
struct Token {
    std::string_view text;
    [[no_unique_address]] Loc loc;
    TokenKind kind = TokenKind::Eof;

    /** True if this token is the punctuator or keyword spelled `spelling`. */
    bool is(std::string_view spelling) const {
        return (kind == TokenKind::Punct || kind == TokenKind::Keyword) && text == spelling;
    }
};

// A run on std's tests holds 300,000 tokens, so each byte more costs it 300 KB.
static_assert(sizeof(Token) <= 32);

/** True if `word` is one of the strings in `list`. */
template <size_t N>
bool contains(const std::array<std::string_view, N> &list, std::string_view word) {
    return std::find(list.begin(), list.end(), word) != list.end();
}

/** True if `word` is a C23 or Cove keyword. */
bool is_keyword(std::string_view word);

/** True for bytes that may stand in an identifier after its first: a Cove name is ASCII (spec 7.1). */
bool is_ident_char(char c);

/** The length of the punctuator the lexer takes at the start of `text`, 0 when none starts it. */
size_t punct_length(std::string_view text);

/** Every C23 and Cove keyword, for the editor index's keyword lines. */
std::span<const std::string_view> keywords();

/** What tokenize records beside the tokens: every comment, in order. */
struct LexRecords {
    std::vector<Comment> comments;
};

/**
 * Converts source text to tokens on demand.
 *
 * Pulling tokens one at a time lets the import pre-pass stop at the end of the import section without lexing the
 * rest of the file. Comments and whitespace are skipped. Preprocessor lines become single Directive tokens, because
 * the frontend does not preprocess yet; they are passed through to the generated C. A first line starting with `#!`
 * is skipped (spec 2.1).
 *
 * Malformed input (an unterminated comment or literal, a stray character) is reported and throws FatalError.
 * A character the supported C leaves out (spec 7.1), a byte beyond ASCII, a universal character name, a digraph or a
 * backslash-newline outside a preprocessor line, is reported and lexing continues; lex_module then stops the build.
 */
class Lexer {
public:
    /**
     * @param file - file to lex.
     * @param start_offset - byte offset to start at; it must lie between tokens.
     * @param records - where to record the comments, or null.
     */
    explicit Lexer(const SourceFile &file, uint32_t start_offset = 0, LexRecords *records = nullptr);

    /** Return the next token; returns Eof tokens forever once the input is exhausted. */
    Token next();

private:
    void skip_trivia();
    bool skip_comment_or_continuation();
    void skip_block_comment();
    Token lex_directive();
    Token lex_number();
    Token lex_quoted(size_t prefix_length);
    Token lex_identifier();
    Token lex_punct();
    size_t string_prefix_length() const;

    char peek(size_t ahead = 0) const;
    void advance(size_t count = 1);
    Token make(TokenKind kind, size_t begin, const Loc &loc) const;
    Loc here() const;
    bool blank_between(size_t from, size_t to) const;

    const SourceFile &_file;
    std::string_view _text;
    size_t _pos = 0;
    bool _at_line_start = true;
    LexRecords *_records = nullptr;
};

/**
 * Lex a whole file.
 * Malformed input is reported and throws FatalError, as Lexer::next does.
 *
 * @param file - file to lex.
 * @param start_offset - byte offset to start at, between tokens; used to skip the import section, which the
 * pre-pass already read.
 * @param records - where to record the comments, or null.
 * @returns the tokens, always terminated by one Eof token.
 */
std::vector<Token> tokenize(const SourceFile &file, uint32_t start_offset, LexRecords *records = nullptr);

/** The word after `#` in a directive, its letters, digits and `_`, such as "ifdef" or "include_next". */
std::string_view directive_name(std::string_view directive);

/** True if the number token `text` is a floating constant: one with a `.` or an exponent. */
bool is_floating_constant(std::string_view text);

/**
 * Report each token that the supported C (spec 7.1) leaves out, on every line, also one the build skips: a rejected
 * word (UNSUPPORTED_WORDS) not next to `::`, a preprocessor line other than the conditionals, `#error`, `#warning` and
 * `#pragma`, a number that C23 6.4.4's grammar does not take, and a character constant of several characters, a `u8`
 * one of several UTF-8 code units.
 *
 * @returns false if it reported any.
 */
bool report_unsupported_tokens(const std::vector<Token> &tokens);

/**
 * The error for `word` when the supported C leaves it out (UNSUPPORTED_WORDS), as `'__thread' is GCC's spelling, …`,
 * else "".
 */
std::string unsupported_word_error(std::string_view word);

/** True for a conditional line: `#if`, `#ifdef`, `#ifndef`, `#elif`, `#elifdef`, `#elifndef`, `#else`, `#endif`. */
bool is_conditional_directive(std::string_view directive);

/** Report `name`, declared in Cove at `loc`, if it contains `__`, which mangled names use (spec 3.6). */
void check_declared_name(std::string_view name, const Loc &loc);

} // namespace cove
