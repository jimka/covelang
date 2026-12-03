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
    TokenKind kind = TokenKind::Eof;
    std::string_view text;
    Loc loc;

    /** True if this token is the punctuator or keyword spelled `spelling`. */
    bool is(std::string_view spelling) const {
        return (kind == TokenKind::Punct || kind == TokenKind::Keyword) && text == spelling;
    }
};

/** True if `word` is one of the strings in `list`. */
template <size_t N>
bool contains(const std::array<std::string_view, N> &list, std::string_view word) {
    return std::find(list.begin(), list.end(), word) != list.end();
}

/** True if `word` is a C23 or Cove keyword. */
bool is_keyword(std::string_view word);

/** Every C23 and Cove keyword, for the editor index's keyword lines. */
std::span<const std::string_view> keywords();

/** What tokenize records beside the tokens: every comment, and each directive's name place, in order. */
struct LexRecords {
    std::vector<Comment> comments;

    /** Per Directive token, the word after its own name, `WIDE` of `#define WIDE 3`; no file when none follows it. */
    std::vector<Loc> directive_names;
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
 * An identifier containing `__` is reported but lexing continues (spec 3.6).
 */
class Lexer {
public:
    /**
     * @param file - file to lex.
     * @param start_offset - byte offset to start at; it must lie between tokens.
     * @param records - where to record the comments and directive names, or null.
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
    uint32_t _line = 1;
    uint32_t _col = 1;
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
 * @param records - where to record the comments and directive names, or null.
 * @returns the tokens, always terminated by one Eof token.
 */
std::vector<Token> tokenize(const SourceFile &file, uint32_t start_offset, LexRecords *records = nullptr);

/** True for an `#include` line. */
bool is_include_directive(std::string_view directive);

/** The word after `#` in a directive, such as "include" or "ifdef". */
std::string directive_name(std::string_view directive);

/** The macro a `#define` or `#undef` line names, `SIZE` in `#define SIZE 16`. */
std::string macro_name(std::string_view directive);

/** True for a conditional line: `#if`, `#ifdef`, `#ifndef`, `#elif`, `#elifdef`, `#elifndef`, `#else`, `#endif`. */
bool is_conditional_directive(std::string_view directive);

/** True for a preprocessor line that `#include`s a `.cove` file, which is an error (spec 2.4). */
bool includes_cove_file(std::string_view directive);

/** Report `name`, declared in Cove at `loc`, if it contains `__`, which mangled names use (spec 3.6). */
void check_declared_name(std::string_view name, const Loc &loc);

} // namespace cove
