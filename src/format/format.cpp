// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "format/format.h"

#include <algorithm>
#include <array>
#include <filesystem>
#include <iostream>
#include <memory>
#include <span>
#include <utility>
#include <vector>

#include "lex/lexer.h"
#include "modules/module_graph.h"
#include "support/diag.h"
#include "support/source.h"

// cove fmt (docs/build/commands.md, Formatting): the whitespace between the tokens of a module's file, laid out by the
// conventions' Formatting rules from the marks its parse left (Module::token_marks), and braces around one-statement
// bodies. Each item and block stands on lines of its own, with the blank lines the conventions ask for; line breaks
// inside a statement stay where they are written.

namespace cove {

namespace {

/** Spaces per block level (docs/conventions.md, Formatting). */
constexpr uint32_t INDENT = 4;

/** Spaces between code and its end-of-line comment (docs/conventions.md, Comments and numbers). */
constexpr uint32_t COMMENT_GAP = 4;

/** The characters a line may hold (docs/conventions.md, Formatting), which aligned comments do not push it past. */
constexpr uint32_t MAX_LINE = 120;

/** The keywords a `(` follows directly, as a call's does: `sizeof(int)`, `[[export("c_name")]]`. */
constexpr auto PAREN_KEYWORDS = std::to_array<std::string_view>(
    {"alignas", "alignof", "export", "sizeof", "static_assert", "typeof", "typeof_unqual", "atomic", "bitint"});

/** The punctuators no space follows: `f(x`, `a[i`, `p->x`, `!x`. */
constexpr auto TIGHT_AFTER = std::to_array<std::string_view>({"(", "[", ".", "->", "?.", "::", "...", "!", "~"});

/** The punctuators no space comes before: `x)`, `a, b`, `x;`. */
constexpr auto TIGHT_BEFORE = std::to_array<std::string_view>({")", "]", ",", ";", "::"});

/** The punctuators that reach into what stands before them: `a.b`, `p->x`, `p?.x`, `a[i]`. */
constexpr auto MEMBER_OPERATORS = std::to_array<std::string_view>({".", "->", "?.", "["});

/** The warning for a body cove fmt leaves without the braces the conventions ask for. */
constexpr std::string_view UNBRACED_BODY =
    "cove fmt adds no braces around this body, as preprocessor lines stand inside it; add them in every branch by hand";

/** The number of code points in `text`, which a UTF-8 continuation byte, 0b10xxxxxx, does not start. */
uint32_t width(std::string_view text) {
    constexpr unsigned TOP_BITS = 0xC0;      // the two bits that tell a continuation byte
    constexpr unsigned CONTINUATION = 0x80;  // their value in one

    return static_cast<uint32_t>(
        std::ranges::count_if(text, [](char c) { return (static_cast<unsigned char>(c) & TOP_BITS) != CONTINUATION; }));
}

/** `text` without the blanks at its end. */
std::string_view trim_end(std::string_view text) {
    return text.substr(0, text.find_last_not_of(" \t") + 1);
}

/** The lines of `text`, without their LFs. */
std::vector<std::string_view> lines_of(std::string_view text) {
    std::vector<std::string_view> lines;

    for (size_t at = 0; at <= text.size();) {
        size_t end = std::min(text.find('\n', at), text.size());
        lines.push_back(text.substr(at, end - at));
        at = end + 1;
    }

    return lines;
}

/** `line` with `shift` more blanks at its start, or fewer if negative. */
std::string shifted(std::string_view line, int64_t shift) {
    size_t lead = std::min(line.find_first_not_of(" \t"), line.size());

    return std::string(static_cast<size_t>(std::max<int64_t>(0, static_cast<int64_t>(lead) + shift)), ' ') +
           std::string(line.substr(lead));
}

/** Whether `line` is in one of the runs of lines `runs`, each its first and last line. */
bool inside(std::span<const std::pair<uint32_t, uint32_t>> runs, uint32_t line) {
    return std::ranges::any_of(runs, [&](const auto &run) { return line >= run.first && line <= run.second; });
}

/** The text of `comment` of `file`, with its lines' blanks at both ends removed, as the safety check compares it. */
std::string comment_text(const SourceFile &file, const Comment &comment) {
    uint32_t begin = file.line_starts[comment.range.line - 1] + comment.range.col - 1;
    uint32_t end = file.line_starts[comment.range.end_line - 1] + comment.range.end_col - 1;
    std::string trimmed;

    for (std::string_view line : lines_of(std::string_view(file.text).substr(begin, end - begin))) {
        line = trim_end(line);
        trimmed.append(line.substr(std::min(line.find_first_not_of(" \t"), line.size()))) += '\n';
    }

    return trimmed;
}

/** The text of a token or comment, and its line. */
using Part = std::pair<std::string, uint32_t>;

/** Each token of `file`, then each comment as comment_text, which the safety checks compare. */
std::vector<Part> parts_of(const SourceFile &file) {
    LexRecords records;
    std::vector<Part> parts;

    for (const Token &token : tokenize(file, 0, &records)) {
        parts.emplace_back(token.text, token.loc.line());
    }

    for (const Comment &comment : records.comments) {
        parts.emplace_back(comment_text(file, comment), comment.range.line);
    }

    return parts;
}

/** A token, a comment, or a run of lines `#if` skips (neither) of the file, with its place and old column. */
struct Piece {
    const Token *token = nullptr;
    const Comment *comment = nullptr;
    size_t index = 0;  // a token's index in the re-lexed tokens
    TokenMark mark;
    uint32_t begin = 0;   // its first byte and the byte after it
    uint32_t end = 0;
    uint32_t line = 0;  // its first and last line
    uint32_t end_line = 0;
    uint32_t col = 0;  // the code points before it on its line
};

/** An open block: of a `{`, or of braces cove fmt adds, not `written` when preprocessor lines stand inside. */
struct Frame {
    uint32_t outer = 0;            // the level of its `}`
    uint32_t inner = 0;            // the level of its items
    uint32_t item_level = 0;       // the level of its current item, which a block in the item stands at
    const Token *item = nullptr;   // its current item's first token
    size_t item_line = 0;          // the item's output line, which continuation lines search from
    int64_t item_shift = 0;        // how many columns the item moved
    bool block = false;            // a block of the file; a brace list's copies the frame around it
    size_t first = 0;              // the line after its `{` or last label, above which no blank line is asked for
    bool written = true;
};

/** An output line, with each token's old and new column, which continuation lines search. */
struct OutLine {
    std::string code;
    std::string comment;  // its one-line end-of-line comment, aligned when the lines are joined
    std::vector<std::pair<uint32_t, uint32_t>> columns;
    bool raw = false;    // a skipped or preprocessor line, written as it is
    bool blank = false;  // a blank line stands above it
    bool waits = false;  // a line of comments alone, indented as the next line of code (joined_lines)
    bool signs = false;  // it holds the end of a declaration's signature (TokenMark::signature_end)
    uint32_t col = 0;    // for one that waits, its first comment's old column, else the column waiting lines take
};

/** The last token written, or an added brace, which decides the gap before the next token and where braces go. */
struct LastToken {
    std::string_view text;
    TokenKind kind = TokenKind::Eof;
    TokenRole role = TokenRole::Other;
    uint32_t end = 0;  // the byte after it in the file
    size_t out = 0;    // its output line, and the byte after it there
    size_t pos = 0;
    size_t below = 0;  // the output line after it and after the comment of several lines that ends its line
    Loc loc;           // its place in the file
};

/**
 * The declaration that an end-of-line comment on a line of the file documents (doc_comment): of those whose signatures
 * end on the line, the one that starts first.
 */
struct Documented {
    uint32_t line = 0;   // the line of the file
    uint32_t first = 0;  // the first byte of the declaration's item
    size_t out = 0;      // the output line its signature ends on, which takes the comment
};

/**
 * Whether one space goes between `a` and `b` on a line, by the first rule that applies (plans/implemented/cove-fmt.md,
 * Spacing): keep a Verbatim pair's spacing, none in `{}` and one after any other `{`, none after an opening bracket,
 * a member operator or a prefix operator, none before a closing bracket, a separator or a postfix operator, none
 * between a callee and its `(` or an operand and its member operator, else one; and one wherever the two punctuators
 * would lex as a longer one, as `- -x` would.
 *
 * @param following - the text of the token after `b`, which tells `a[i]` from `a [[attr]]`.
 */
bool spaced(const LastToken &a, const Piece &b, std::string_view following) {
    using enum TokenRole;
    std::string_view x = a.text;
    std::string_view y = b.token->text;
    TokenRole role = b.mark.role;

    if (a.role == Verbatim && role == Verbatim) {
        return a.end < b.begin;
    }

    if (x == "{" || role == Block) {
        return y != "}";
    }

    bool closes = x == ")" || x == "]" || (a.role == Angle && x != "<");
    bool word = a.kind != TokenKind::Punct;
    bool callee = a.kind == TokenKind::Identifier || contains(PAREN_KEYWORDS, x) || closes;
    bool tight = contains(TIGHT_AFTER, x) || a.role == Prefix || a.role == Pointer || a.role == CastClose ||
                 a.role == Tight || (a.role == Angle && x == "<") || contains(TIGHT_BEFORE, y) || role == Angle ||
                 role == Tight || (role == Other && (y == "++" || y == "--" || y == ":")) ||
                 (y == "(" && role != Spaced && callee) ||
                 (contains(MEMBER_OPERATORS, y) && (y != "[" || following != "[") && (word || closes || x == "}"));
    bool glued = a.kind == TokenKind::Punct && b.token->kind == TokenKind::Punct &&
                 punct_length(std::string(x) + std::string(y)) != x.size();

    return !tight || glued;
}

/** Lays out one module's file (format_module). */
class Formatter {
public:
    explicit Formatter(const Module &module) : _module(module), _file(*module.file) {}

    /** The formatted text, or nullopt after reporting that it does not read as the file does. */
    std::optional<std::string> run() {
        collect_pieces();
        _frames.emplace_back();

        // A script's interpreter line, which the lexer skips (spec 2.1).
        if (_file.text.starts_with("#!")) {
            push_line(std::string(_file.line_text(1)), 0, true);
            _start.end_line = 1;
        }

        for (size_t i = 0; i < _pieces.size(); i++) {
            const Piece &piece = _pieces[i];
            _indent = piece.line > _prev->end_line ? piece.col : _indent;

            if (piece.comment != nullptr) {
                i = place_comment(i);
            } else if (piece.token != nullptr && piece.token->kind != TokenKind::Directive) {
                place_token(piece);
            } else {
                place_raw(piece);
            }

            _prev = &_pieces[i];
        }

        end_item();
        flush_closes();
        std::string text = joined_lines();

        return reads_same(text) ? std::optional(text) : std::nullopt;
    }

private:
    /**
     * Re-lex the whole file and gather its tokens, its comments outside preprocessor lines and its skipped runs in
     * source order, each token with its mark, the tokens of skipped lines left out.
     */
    void collect_pieces() {
        _tokens = tokenize(_file, 0, &_records);
        _added.assign(_tokens.size(), {0, 0});
        std::vector<std::pair<uint32_t, uint32_t>> raw = _module.skipped;  // and each preprocessor line's lines
        size_t marked = 0;  // the first token of module.tokens not before the token at hand

        for (size_t i = 0; i + 1 < _tokens.size(); i++) {
            const Token &token = _tokens[i];
            auto lines = static_cast<uint32_t>(std::ranges::count(token.text, '\n'));
            Piece piece = place_of(token.loc.offset, token.loc.offset + static_cast<uint32_t>(token.text.size()),
                                   token.loc.line(), token.loc.line() + lines);
            piece.token = &token;
            piece.index = i;

            while (marked < _module.tokens.size() && _module.tokens[marked].loc.offset < token.loc.offset) {
                marked++;
            }

            if (marked < _module.token_marks.size() && _module.tokens[marked].loc.offset == token.loc.offset) {
                piece.mark = _module.token_marks[marked];
            }

            // The import section, which the parser does not read: each line starts with `import` or `export`.
            bool imports = token.loc.offset < _module.imports.end;
            piece.mark.item_start |= imports && (token.is("import") || token.is("export"));

            if (!inside(_module.skipped, piece.line)) {
                _pieces.push_back(piece);
            }

            if (token.kind == TokenKind::Directive) {
                raw.emplace_back(piece.line, piece.end_line);
            }
        }

        for (const Comment &comment : _records.comments) {
            const TextRange &range = comment.range;

            if (!inside(raw, range.line)) {
                _pieces.push_back(place_of(_file.line_starts[range.line - 1] + range.col - 1,
                                           _file.line_starts[range.end_line - 1] + range.end_col - 1, range.line,
                                           range.end_line));
                _pieces.back().comment = &comment;
            }
        }

        for (const auto &[first, last] : _module.skipped) {
            size_t end = last < _file.line_starts.size() ? _file.line_starts[last] - 1 : _file.text.size();
            _pieces.push_back(place_of(_file.line_starts[first - 1], static_cast<uint32_t>(end), first, last));
        }

        std::ranges::sort(_pieces, {}, &Piece::begin);
    }

    /** A piece from byte `begin` up to `end`, from line `line` to `end_line`, with its old column. */
    Piece place_of(uint32_t begin, uint32_t end, uint32_t line, uint32_t end_line) const {
        uint32_t start = _file.line_starts[line - 1];
        uint32_t col = width(std::string_view(_file.text).substr(start, begin - start));

        return Piece{nullptr, nullptr, 0, {}, begin, end, line, end_line, col};
    }

    /**
     * Push an output line holding `code`, written as it is when `raw`. A line of code gives the comment lines waiting
     * before it the column `col`; a line that `waits` had its first comment at the old column `col`.
     */
    OutLine &push_line(std::string code, uint32_t col, bool raw = false, bool waits = false) {
        OutLine &line = _lines.emplace_back();
        line.code = std::move(code);
        line.col = col;
        line.raw = raw;
        line.waits = waits;

        return line;
    }

    /** Write `piece`'s token, at the start of a line or on the line of the token before it (starts_line). */
    void place_token(const Piece &piece) {
        flush_closes();
        open_added_body(piece);
        bool closes = closes_block(piece);
        bool starts = starts_line(piece);
        bool item = piece.mark.item_start && (starts || _lines.back().waits);
        size_t below = _last.below;  // the line below the item before this one
        bool over_lines = (item || closes) && end_item();

        if (starts) {
            uint32_t col = line_col(piece, closes, piece.col);
            uint32_t lead = closes ? _frames.back().inner * INDENT : col;
            push_line(std::string(col, ' '), lead).blank = !closes && blank_above(piece);
        } else if (_lines.back().waits) {
            // After comments that start its line: the line moves as if the token started it.
            OutLine &line = _lines.back();
            uint32_t col = line_col(piece, closes, line.col);
            line.code = shifted(line.code, static_cast<int64_t>(col) - line.col);
            line.col = col;
            line.waits = false;
        }

        bool noted = _prev->comment != nullptr && piece.line == _prev->end_line;
        bool gap = !starts && spaced(_last, piece, _tokens[piece.index + 1].text);
        append(piece, noted && !starts ? source_blanks(piece) : gap ? " " : "");

        if (item) {
            start_item(piece, below, over_lines);
        }

        if (piece.mark.signature_end) {
            end_signature(piece);
        }

        if (piece.token->is("return") && piece.mark.role != TokenRole::Verbatim) {
            ask_blank(_frames.back());
        }

        track_braces(piece);
        close_bodies(piece);
    }

    /** Whether `piece` is the `}` of a block. */
    bool closes_block(const Piece &piece) const {
        return piece.token->is("}") && _frames.back().block;
    }

    /**
     * Whether the token `piece` starts an output line: an item does, and a block's `}` but in `{}`, while a block's
     * `{` and what goes on after a `}`, an `else` or a `defer` (goes_on) join the line before, unless comments or
     * preprocessor lines stand between; any other token keeps the line break the file has.
     */
    bool starts_line(const Piece &piece) const {
        bool written = _lines.empty() || piece.line > _prev->end_line;

        if (closes_block(piece)) {
            return !opens() || _prev->comment != nullptr;
        }

        if (!written && _lines.back().waits) {
            return false;
        }

        bool item = piece.mark.item_start && !(piece.token->is(";") && goes_on());
        bool opener = piece.token->is("{") && piece.mark.role == TokenRole::Block;
        bool joins = opener ? !item || _last.text == ":" : !item && goes_on();

        return joins ? written && _last.below != _lines.size() : item || written;
    }

    /** The text of `piece` in the file. */
    std::string_view text_of(const Piece &piece) const {
        return std::string_view(_file.text).substr(piece.begin, piece.end - piece.begin);
    }

    /** The blanks the file has between the piece before `piece` and it, on one line. */
    std::string source_blanks(const Piece &piece) const {
        return _file.text.substr(_prev->end, piece.begin - _prev->end);
    }

    /** Write `piece`'s token after `gap` on the last line, and record its columns (the line's start when it joined). */
    void append(const Piece &piece, std::string_view gap) {
        OutLine &line = _lines.back();
        line.code += gap;
        bool joins = !gap.empty() && piece.line > _prev->end_line;
        line.columns.emplace_back(piece.col, joins ? line.code.find_first_not_of(' ') : width(line.code));
        line.code += piece.token->text;
        _code = piece.end <= _module.imports.end ? _lines.size() : _code;
        _last = LastToken{piece.token->text, piece.token->kind, piece.mark.role, piece.end,
                          _lines.size() - 1,  line.code.size(),  _lines.size(),   piece.token->loc};
    }

    /** Whether the last token is the `}` of a block, an `else` or a `defer`, whose line what goes on after it joins. */
    bool goes_on() const {
        return (_last.text == "}" && _last.role == TokenRole::Block) ||
               ((_last.text == "else" || _last.text == "defer") && _last.role != TokenRole::Verbatim);
    }

    /** Whether the last line ends with a block's `{`, after which no blank line stands. */
    bool opens() const {
        return _last.below == _lines.size() && _last.text == "{" && _last.role == TokenRole::Block;
    }

    /** Make the last token, as far as what follows it goes, the block's brace `text` that cove fmt added after it. */
    void added_brace(std::string_view text) {
        _last.text = text;
        _last.kind = TokenKind::Punct;
        _last.role = TokenRole::Block;
    }

    /**
     * The column of a line that `piece` starts: a frame's `}` at its outer level, an item at its frame's inner level, a
     * label one level out, a block's `{` and what goes on (goes_on) at the inner level, and any other token, a
     * continuation line, at the new column of a token of the current item's lines that had its old column, the nearest
     * first, else moved as the item.
     *
     * @param old - the line's old column, `piece`'s or that of the comment before it.
     * @param closes - `piece` is the `}` of a frame.
     */
    uint32_t line_col(const Piece &piece, bool closes, uint32_t old) const {
        const Frame &frame = _frames.back();

        if (closes) {
            return frame.outer * INDENT;
        }

        if (piece.mark.item_start) {
            return (frame.inner - (is_label(piece) && frame.inner > 0 ? 1 : 0)) * INDENT;
        }

        if (piece.mark.role == TokenRole::Block || goes_on()) {
            return frame.inner * INDENT;
        }

        for (size_t i = _lines.size(); i-- > frame.item_line && i < _lines.size();) {
            for (const auto &[old_col, new_col] : _lines[i].columns) {
                if (old_col == old) {
                    return new_col;
                }
            }
        }

        return static_cast<uint32_t>(std::max<int64_t>(0, old + frame.item_shift));
    }

    /**
     * End the current item of the innermost frame at the last token.
     *
     * @returns whether it is over several lines, outside the import section, for which it gets a blank line above it.
     */
    bool end_item() {
        Frame &frame = _frames.back();
        frame.first = _last.text == ":" || _last.text == "{" ? _last.below : frame.first;
        bool over_lines = _last.out > frame.item_line && _last.end > _module.imports.end;

        if (over_lines) {
            ask_blank(frame);
        }

        return over_lines;
    }

    /**
     * Make `piece`, the first token of the last line, its frame's current item. A blank line goes above `below`, the
     * line below the item before it, when that was `over_lines` and no label follows, or was the last import.
     */
    void start_item(const Piece &piece, size_t below, bool over_lines) {
        Frame &frame = _frames.back();
        const OutLine &line = _lines.back();
        bool exports = piece.token->is("export") && frame.item != nullptr && frame.item->is("import");

        _lines[below].blank |= ((over_lines && !is_label(piece)) || exports) && !_lines[below].raw;
        frame.item_level = line.col / INDENT;
        frame.item = piece.token;
        frame.item_line = _lines.size() - 1;
        frame.item_shift = static_cast<int64_t>(line.col) - _indent;
        frame.first = is_label(piece) ? _lines.size() : frame.first;
    }

    /** Give the comment at the end of `piece`'s line to the signature ending at `piece`, if its item starts first. */
    void end_signature(const Piece &piece) {
        uint32_t first = _frames.back().item->loc.offset;
        _lines.back().signs = true;

        if (piece.end_line != _documented.line || first < _documented.first) {
            _documented = {piece.end_line, first, _lines.size() - 1};
        }
    }

    /** Whether `piece` starts a `case` or `default` label. */
    static bool is_label(const Piece &piece) {
        return piece.token->is("case") || piece.token->is("default");
    }

    /**
     * Put a blank line above the current item of `frame` and the comment lines directly above it, but at the start of
     * its block, after a label and after a preprocessor line.
     */
    void ask_blank(const Frame &frame) {
        size_t top = frame.item_line;

        while (top > 0 && _lines[top - 1].waits && !_lines[top].blank) {
            top--;
        }

        _lines[top].blank |= top > frame.first && !_lines[top - 1].raw;
    }

    /**
     * Whether a blank line goes above `piece` at once: where the file has one, but not at the start and after a block's
     * `{`, and after a comment moved off the line of its code (place_comment), which is not about `piece`.
     */
    bool blank_above(const Piece &piece) const {
        if (_lines.empty() || opens()) {
            return false;
        }

        bool moved = _lines.back().waits && _prev->line == _last.loc.line();

        return moved || piece.line > _prev->end_line + 1;
    }

    /** Push a frame for the block that a `{` of the file, or else an added brace, opens in the current item. */
    void push_frame(bool block, bool written) {
        const Frame &around = _frames.back();
        _frames.push_back(Frame{around.item_level, around.item_level + 1, around.item_level + 1, nullptr, _last.out,
                                around.item_shift, block, _last.below, written});
    }

    /** Open a frame at a `{`, a block's or a copy of the current one for a brace list, and close it at its `}`. */
    void track_braces(const Piece &piece) {
        if (piece.token->is("{") && piece.mark.role == TokenRole::Block) {
            push_frame(true, true);
        } else if (piece.token->is("{")) {
            _frames.push_back(_frames.back());
            _frames.back().block = false;
        } else if (piece.token->is("}") && _frames.size() > 1) {
            if (closes_block(piece)) {
                _last.role = TokenRole::Block;
            }

            _frames.pop_back();
        }
    }

    /**
     * At the first token of an unbraced body, write ` {` right after the token before it and open the body's frame;
     * for a body with preprocessor lines inside, open a frame without braces and warn.
     */
    void open_added_body(const Piece &piece) {
        if (piece.mark.body == BodyStart::None) {
            return;
        }

        bool written = piece.mark.body != BodyStart::Conditional;
        push_frame(false, written);

        if (!written) {
            warning(_last.loc, std::string(UNBRACED_BODY));

            return;
        }

        if (_last.below < _lines.size()) {
            _lines[_last.below].blank = false;  // above a comment between the head and the body
        }

        _lines[_last.out].code.insert(_last.pos, " {");
        _last.pos += 2;
        added_brace("{");
        _added[piece.index].first++;
    }

    /** Close the bodies that end at `piece`; their added `}`s wait for its end-of-line comment (flush_closes). */
    void close_bodies(const Piece &piece) {
        for (uint8_t k = 0; k < piece.mark.braces_after && _frames.size() > 1; k++) {
            end_item();
            Frame frame = _frames.back();
            _frames.pop_back();

            if (!frame.written) {
                continue;
            }

            _added[piece.index].second++;
            _closes.push_back(frame.outer);
        }
    }

    /** Write the added `}`s of the bodies that ended, each on a line of its own, after the last one's comment. */
    void flush_closes() {
        for (uint32_t outer : _closes) {
            push_line(std::string(outer * INDENT, ' ') + "}", outer * INDENT);
            _last.out = _lines.size() - 1;
            _last.below = _lines.size();
            added_brace("}");
        }

        _closes.clear();
    }

    /** Copy a preprocessor line, from column 1, or a run of lines `#if` skips, as it is written. */
    void place_raw(const Piece &piece) {
        flush_closes();
        bool blank = blank_above(piece);

        for (std::string_view line : lines_of(text_of(piece))) {
            push_line(std::string(line), _frames.back().inner * INDENT, true).blank = blank;
            blank = false;
        }
    }

    /**
     * Write comment `i`'s piece: at the end of a line of code, with the comments after it there, four spaces after the
     * code, aligned later (joined_lines), on the line of the declaration it documents (Documented), else on the last
     * line, unless it would document the declaration there; inside a line with the blanks written before it, but on the
     * next token's line when that starts one; alone on its lines, indented as the next line of code. Its later lines
     * move as its first line did.
     *
     * @returns the last comment it wrote.
     */
    size_t place_comment(size_t i) {
        const Piece &piece = _pieces[i];
        size_t last = i;  // the last of the comments in a row on its line

        while (last + 1 < _pieces.size() && _pieces[last + 1].comment != nullptr &&
               _pieces[last + 1].line == piece.end_line) {
            last++;
        }

        bool same_line = !_lines.empty() && piece.line == _prev->end_line;
        bool after_code = same_line && !_lines.back().waits;
        bool documents = piece.line == _documented.line;
        OutLine *end = after_code ? &_lines[documents ? _documented.out : _lines.size() - 1] : nullptr;
        bool taken = after_code && (!end->comment.empty() || (end->signs && !documents));

        if (after_code && !taken && _pieces[last].comment->alone_after && piece.line == _pieces[last].end_line) {
            end->comment = _file.text.substr(piece.begin, _pieces[last].end - piece.begin);

            return last;
        }

        flush_closes();
        auto next = std::find_if(_pieces.begin() + static_cast<ptrdiff_t>(i), _pieces.end(),
                                 [](const Piece &after) { return after.token != nullptr; });
        bool leads =
            next != _pieces.end() && next->line == piece.end_line && (closes_block(*next) || starts_line(*next));

        if (!same_line || taken || (after_code && leads)) {
            push_line(std::string(piece.col, ' '), piece.col, false, true).blank = blank_above(piece);
            same_line = false;
        }

        std::vector<std::string_view> lines = lines_of(text_of(piece));
        OutLine &line = _lines.back();
        line.code += same_line ? source_blanks(piece) : "";
        int64_t shift = static_cast<int64_t>(width(line.code)) - piece.col;
        line.code += lines.front();
        bool waits = line.waits;
        uint32_t old = line.col;

        for (size_t k = 1; k < lines.size(); k++) {
            if (waits) {
                push_line(std::string(lines[k]), old, false, true);
            } else {
                push_line(shifted(lines[k], shift), 0);
                _last.below = _lines.size();
            }
        }

        return i;
    }

    /**
     * The output lines as one text: each line of comments alone indented as the next line of code, its later lines
     * moved as its first, the one-line end-of-line comments of consecutive lines at one column (align_comments), no
     * blanks at a line's end but on raw lines, no blank lines at the end, one LF after the last line.
     */
    std::string joined_lines() {
        uint32_t lead = 0;  // at the end of the file, column 0

        for (size_t i = _lines.size(); i-- > 0;) {
            OutLine &line = _lines[i];

            if (line.waits) {
                line.code = shifted(line.code, static_cast<int64_t>(lead) - line.col);
            } else {
                lead = line.col;
            }
        }

        std::string text;

        for (size_t i = 0; i < _lines.size(); i++) {
            if (i == 0 || _lines[i - 1].comment.empty() || _lines[i].blank || i == _code) {
                align_comments(i, i < _code ? _code : _lines.size());
            }

            text += _lines[i].blank ? "\n" : "";
            text.append(_lines[i].raw ? std::string_view(_lines[i].code) : trim_end(_lines[i].code)) += '\n';
        }

        return text;
    }

    /**
     * Put the end-of-line comments of the consecutive lines from `begin`, before `stop`, at one column, four spaces
     * past the longest code; a comment that would end past MAX_LINE there stays four spaces after its code.
     */
    void align_comments(size_t begin, size_t stop) {
        size_t end = begin;
        uint32_t col = 0;

        for (; end < stop && !_lines[end].comment.empty() && (end == begin || !_lines[end].blank); end++) {
            col = std::max(col, width(_lines[end].code) + COMMENT_GAP);
        }

        for (size_t i = begin; i < end; i++) {
            uint32_t code = width(_lines[i].code);
            uint32_t at = col + width(_lines[i].comment) > MAX_LINE ? code + COMMENT_GAP : col;
            _lines[i].code += std::string(at - code, ' ') + _lines[i].comment;
        }
    }

    /**
     * The safety check: whether `text` lexes to the file's tokens, with the added braces in their places, then to its
     * comments in any order, each line's blanks at both ends aside; else report the line where it first differs.
     */
    bool reads_same(const std::string &text) const {
        std::unique_ptr<SourceFile> formatted = make_source(_file.path, text);
        std::vector<Part> read;
        std::vector<Diagnostic> found;

        try {
            DiagnosticScope scope(found, loc_at(*formatted, 0), loc_at(*formatted, static_cast<uint32_t>(text.size())));
            read = parts_of(*formatted);
        } catch (const FatalError &) {
            read.clear();
        }

        std::vector<std::string> expected;

        for (size_t i = 0; i < _tokens.size(); i++) {
            expected.insert(expected.end(), _added[i].first, "{");
            expected.emplace_back(_tokens[i].text);
            expected.insert(expected.end(), _added[i].second, "}");
        }

        auto code = static_cast<ptrdiff_t>(expected.size());

        for (const Comment &comment : _records.comments) {
            expected.push_back(comment_text(_file, comment));
        }

        std::ranges::sort(expected.begin() + code, expected.end());
        std::ranges::sort(read.begin() + std::min(code, std::ssize(read)), read.end());
        auto [at, missing] = std::ranges::mismatch(read, expected, {}, &Part::first);

        if (found.empty() && at == read.end() && missing == expected.end()) {
            return true;
        }

        error_general("cove fmt cannot format '" + _file.path + "': its formatted text reads differently at line " +
                      std::to_string(at != read.end() ? at->second : _lines.size()) +
                      ", which is a bug in cove fmt; the file is left as it was");

        return false;
    }

    const Module &_module;
    const SourceFile &_file;
    std::vector<Token> _tokens;
    LexRecords _records;
    std::vector<Piece> _pieces;
    Piece _start;                 // before the first piece: after the `#!` line, if any
    const Piece *_prev = &_start;  // the piece placed last
    uint32_t _indent = 0;          // the old column of the first piece on the line of the piece at hand

    /** By re-lexed token: how many added `{` come before it and added `}` after it, which the safety check expects. */
    std::vector<std::pair<uint8_t, uint8_t>> _added;

    std::vector<OutLine> _lines;
    std::vector<Frame> _frames;
    std::vector<uint32_t> _closes;  // the levels of the added `}`s waiting for their lines
    LastToken _last;
    Documented _documented;
    size_t _code = 0;  // the output line below the import section, across whose end no comments line up
};

/**
 * `text`, whose import section can be read, with that sorted (sorted_imports) and laid out, and a blank line below it;
 * nullopt after reporting that the safety check failed: sorting keeps every token and comment.
 */
std::optional<std::string> sort_imports(const std::string &path, const std::string &text) {
    std::unique_ptr<SourceFile> file = make_source(path, text);
    ImportSection section;
    scan_import_section(*file, section);

    if (section.imports.empty()) {
        return text;
    }

    SortedImports sorted = sorted_imports(*file, section);
    std::string above = text.substr(0, sorted.begin) + (sorted.text.starts_with('\n') ? "\n" : "");
    size_t code = std::min(text.find_first_not_of(" \t\n", sorted.end), text.size());
    size_t line = text.rfind('\n', code) + 1;  // the code's indentation is its own, but on the last import's line
    std::string below = text.substr(line > sorted.end ? line : code);
    std::vector<Part> before = parts_of(*make_source(path, text.substr(sorted.begin, sorted.end - sorted.begin)));

    // The section alone, a file without declarations, needs no marks but those of its own lines.
    Module lines;
    lines.file = make_source(path, std::move(sorted.text));
    scan_import_section(*lines.file, lines.imports);
    std::vector<Part> after = parts_of(*lines.file);
    std::ranges::sort(before, {}, &Part::first);
    std::ranges::sort(after, {}, &Part::first);

    if (!std::ranges::equal(before, after, {}, &Part::first, &Part::first)) {
        error_general("cove fmt cannot sort the imports of '" + path +
                      "': the sorted text holds other words, which is a bug in cove fmt; the file is left as it was");

        return std::nullopt;
    }

    std::optional<std::string> laid_out = Formatter(lines).run();

    return laid_out ? std::optional(above + *laid_out + (below.empty() ? "" : "\n") + below) : std::nullopt;
}

} // namespace

std::optional<std::string> format_module(const Module &module, ImportOrder imports) {
    std::optional<std::string> text = imports == ImportOrder::Only ? module.file->text : Formatter(module).run();

    return text && imports != ImportOrder::Keep ? sort_imports(module.file->path, *text) : text;
}

bool format_program(const Program &program, const FormatRequest &request) {
    bool ok = true;
    bool found = request.print.empty();
    std::vector<std::string> changed;

    for (const auto &module : program.modules) {
        bool own = program.project_build ? module->in_source_root : module.get() == program.entry;
        std::error_code error;
        bool printed = !request.print.empty() && std::filesystem::equivalent(module->file->path, request.print, error);

        if ((!own && !(request.libraries && !module->in_source_root)) || (!request.print.empty() && !printed)) {
            continue;
        }

        found = true;
        std::optional<std::string> text = format_module(*module, request.imports);

        if (!text) {
            ok = false;
        } else if (printed) {
            std::cout << *text;
        } else if (*text != module->file->text && !request.check && !write_source(module->file->path, *text)) {
            ok = false;
        } else if (*text != module->file->text) {
            changed.push_back(module->file->path);
        }
    }

    // A file no module of the run is in, such as another target's target file, is not read (spec 2.7).
    auto unread = [&](const std::string &path) {
        return "'" + path + "' is not formatted: " + why_unread(program, path);
    };
    auto read = [&](const std::string &path) {
        std::error_code error;

        return std::ranges::any_of(program.modules, [&](const auto &module) {
            return std::filesystem::equivalent(module->file->path, path, error);
        });
    };

    // A missing file, or one formatted only in another run, such as an imported module's without --libraries.
    if (std::error_code error; !found && (read(request.print) || !std::filesystem::exists(request.print, error))) {
        error_general("'" + request.print + "' is not a file cove fmt formats in this run");
    } else if (!found) {
        error_general(unread(request.print));
    }

    std::ranges::sort(changed);

    for (const std::string &path : changed) {
        std::cout << path << '\n';
    }

    for (const std::string &path : request.print.empty() ? program.source_files : std::vector<std::string>{}) {
        if (!read(path)) {
            note({}, unread(path));
        }
    }

    return ok && found && !(request.check && !changed.empty());
}

} // namespace cove
