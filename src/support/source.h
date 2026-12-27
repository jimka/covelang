// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <cstdint>
#include <istream>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace cove {

/**
 * A source file loaded into memory.
 *
 * Tokens and AST nodes hold views into `text`, so a SourceFile must outlive everything parsed from it.
 */
struct SourceFile {
    std::string path;
    std::string text;
    std::vector<uint32_t> line_starts;

    /**
     * Return the text of one line, without its line terminator.
     *
     * @param line - 1-based line number.
     */
    std::string_view line_text(uint32_t line) const;
};

/** `text` without the blanks at its ends. */
std::string_view trimmed(std::string_view text);

/** A line and a column of a file, each 1-based, the column counted in bytes; zeros for none. */
struct Spot {
    uint32_t line = 0;
    uint32_t col = 0;
};

/**
 * A position in a source file; a default Loc has no file.
 *
 * A program holds a million or so, so it is only what the rest follows from, and a node that holds one declares it
 * `[[no_unique_address]]`, which lets the next fields use the four bytes after its offset.
 */
struct Loc {
    const SourceFile *file = nullptr;
    uint32_t offset = 0;

    /** Its line and column, found in the file's line_starts; zeros for no file. */
    Spot spot() const;

    uint32_t line() const { return spot().line; }
    uint32_t col() const { return spot().col; }
};

/** The place of byte `offset` of `file`. */
inline Loc loc_at(const SourceFile &file, uint32_t offset) {
    return Loc{&file, offset};
}

/** True if `loc` is on a later line than `before`, a place before it in the same file. */
bool on_later_line(const Loc &loc, const Loc &before);

/** A range of a file: its first line and column and its last line and the column after its last byte; 0 for none. */
struct TextRange {
    uint32_t line = 0;
    uint32_t col = 0;
    uint32_t end_line = 0;
    uint32_t end_col = 0;

    bool operator==(const TextRange &) const = default;
};

/** A comment: its range, whether it starts with `//`, whether only blanks stand before it and after it on its lines. */
struct Comment {
    TextRange range;
    bool line_comment = false;
    bool alone_before = false;
    bool alone_after = false;
};

/**
 * The doc comment of the declaration from line `first` to line `signature`, its signature's last (docs/editors.md):
 * a comment on that last line with code before it and nothing after it; else the comment alone on its lines that ends
 * on the line above `first`, widened for a `//` comment up through the `//` comments alone on the lines directly
 * above it. A 0 line for none.
 *
 * @param comments - the comments of the declaration's file, in order.
 */
TextRange doc_comment(std::span<const Comment> comments, uint32_t first, uint32_t signature);

/**
 * The module doc comment of `file` (docs/conventions.md, Modules, types and traits): the first block comment that
 * opens with two asterisks, a doc block, and stands alone on its lines before line `first`, that of the file's first
 * token, unless it ends on the line above while that token starts a declaration, whose doc comment it then is
 * (doc_comment). A 0 line for none.
 *
 * @param comments - the comments before the file's first token, in order.
 * @param declaration - whether the first token starts a declaration, not an import, an export line or a directive.
 */
TextRange module_doc_comment(std::span<const Comment> comments, uint32_t first, bool declaration,
                             const SourceFile &file);

/**
 * Why load_source returned null for `path`: its size of 4 GiB or more, or "cannot read '<name>'".
 *
 * @param name - the file as the message names it: `path`, or the spelling the user gave for it.
 */
std::string unreadable_source(const std::string &path, const std::string &name);

/**
 * Read a file into memory.
 *
 * @param path - path to read; also used as the file's name in diagnostics and #line directives.
 * @returns the loaded file, or nullptr if it cannot be read.
 */
std::unique_ptr<SourceFile> load_source(const std::string &path);

/** A SourceFile of `text` named `path`, its line starts filled: how every SourceFile is made. */
std::unique_ptr<SourceFile> make_source(const std::string &path, std::string text);

/** Read the whole file at `path` into `text`; false if it cannot be opened. */
bool read_file(const std::string &path, std::string &text);

/**
 * Read files that replace saved ones from `in`: each a line `<bytes> <path>`, then that many bytes of text, at most
 * 64 MiB, until the end. load_source then gives a file of the same canonical path that text instead of reading it.
 *
 * @returns false after reporting the input malformed.
 */
bool read_unsaved(std::istream &in);

/** The paths read_unsaved read a text for, canonical, sorted. */
std::vector<std::string> unsaved_paths();

/** The text read_unsaved read for `path`, compared canonically; null when it read none. */
const std::string *unsaved_text(const std::string &path);

/** Whether `path` is a regular file or has a text read_unsaved read, as module search and test discovery ask. */
bool source_exists(const std::string &path);

/**
 * Write `text` to a file that cove can write again, replacing its contents, which a failure loses. A file that already
 * holds `text` is left untouched.
 *
 * @returns false after reporting "cannot write '<path>'" and why if the file cannot be written.
 */
bool write_file(const std::string &path, const std::string &text);

/**
 * Write `text` to a file of the user's, as write_file but by replace_file, so that a failure leaves what it held. A
 * symbolic link stays one; a file that may not be written, or whose directory takes no new file, is an error.
 */
bool write_source(const std::string &path, const std::string &text);

/** The ending of a file being written, which a rename then puts in its place (replace_file). */
inline constexpr std::string_view TEMP_SUFFIX = ".tmp";

/**
 * Write `text` to a file of this process's own beside `path`, then rename it to `path`, so that no reader sees half of
 * it and a failure leaves `path` as it was; a file that was there gives the new one its mode, and where it may its owner.
 *
 * @returns false, with errno set, if the file cannot be written.
 */
bool replace_file(const std::string &path, const std::string &text);

/**
 * The cache home of the XDG base directory rules: `$XDG_CACHE_HOME`, else `$HOME/.cache`, each only if absolute; ""
 * when neither is.
 */
std::string cache_home();

/**
 * The size above which cove prunes a directory of the cache home, the C headers' or the scripts': 1 GiB, room for a few
 * dozen builds' keys of all of std (29 MB each) while bounding what a user's home keeps; a setting is no plan's yet.
 */
inline constexpr std::uintmax_t CACHE_LIMIT = std::uintmax_t{1} << 30;

/** What pruning leaves, three quarters of CACHE_LIMIT, so that the runs after it do not need to prune again at once. */
inline constexpr std::uintmax_t CACHE_KEEP = CACHE_LIMIT / 4 * 3;

/**
 * A digest of the path and the content (file_digest) of each file of `paths`, in order, to tell whether any changed.
 *
 * @returns the digest, or "" if one of the files cannot be read.
 */
std::string files_digest(const std::vector<std::string> &paths);

/**
 * The digest of the text this run read `path` with, or "" when it cannot be read. The run's first reading counts,
 * whether this function's or one note_read tells of, until write_file writes the file: what cove made of a file and what
 * it records of it (files_digest) then agree, and a file saved since differs from the record in the next run.
 */
const std::string &file_digest(const std::string &path);

/** Tell file_digest that this run read `path` as `text`; whether the first reading had that text too. */
bool note_read(const std::string &path, std::string_view text);

/** A digest of `text`, to tell whether it changed. */
std::string text_digest(std::string_view text);

/** The non-empty lines of the file `record` that `current` does not hold, in order; none if `record` cannot be read. */
std::vector<std::string> dropped_lines(const std::string &record, const std::vector<std::string> &current);

/**
 * Each identifier of `text`, C tokens, in order, within it: none inside a string or character literal or a number, a
 * digit separator's included, nor a literal's prefix, as `L` in `L"x"`.
 */
std::vector<std::string_view> c_identifiers(std::string_view text);

/** The tokens of the C text `text`, but each character of a punctuator by itself. */
std::vector<std::string_view> c_tokens(std::string_view text);

} // namespace cove
