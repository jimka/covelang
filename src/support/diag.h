// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "support/source.h"

namespace cove {

/** Thrown after a fatal diagnostic to abandon work on the current file. The diagnostic is already reported. */
struct FatalError {};

/** Report an error at a source location. */
void error(const Loc &loc, const std::string &message);

/** Report a warning at a source location. */
void warning(const Loc &loc, const std::string &message);

/**
 * Report later warnings as errors (`-Werror`, spec 6): they print as errors with " [-Werror]" appended and count in
 * error_count().
 */
void set_warnings_as_errors(bool enabled);

/** Hold every diagnostic back while `quiet` is true, to be taken by take_held_diagnostics; errors are still counted. */
void set_diagnostics_quiet(bool quiet);

/** The text of the diagnostics held back while quiet since the last call, which it forgets (cove query). */
std::string take_held_diagnostics();

/** An error, warning or note at a source location that postpone_diagnostics kept: `report(loc, message)` reports it. */
struct PostponedDiagnostic {
    void (*report)(const Loc &loc, const std::string &message);
    Loc loc;
    std::string message;

    bool is_error() const { return report == static_cast<decltype(report)>(&error); }
};

/** What postpone_diagnostics keeps: in `into`, unless null, each diagnostic of a file's text from `from` to `to`. */
struct Postponement {
    std::vector<PostponedDiagnostic> *into = nullptr;
    Loc from;
    Loc to;
};

/**
 * Keep each error and warning at a place `postponement` covers, with its notes, rather than report or count it, for a
 * check whose outcome a later stage decides, while that of another place is reported; the postponement before. Not
 * set_diagnostics_quiet's holding back, which keeps the text of every diagnostic, counted, for cove query.
 */
Postponement postpone_diagnostics(const Postponement &postponement);

/**
 * Count later errors from `from` to `to` without printing them, nor warnings there: an error printed already says that
 * this text is not finished, and what a check finds wrong with it may be only what is missing. Nothing while
 * diagnostics are postponed, as that error is not printed then: the parser tries a reading it may drop.
 */
void mark_unfinished(const Loc &from, const Loc &to);

/** Forget which errors were reported, so that a later check in this process counts its own (cove query). */
void forget_reported_errors();

/** Report a note that adds context to the previous diagnostic. */
void note(const Loc &loc, const std::string &message);

/** One edit of a fix: `length` bytes at `at` replaced by `text`; an insertion for length 0. */
struct Edit {
    Loc at;
    uint32_t length = 0;
    std::string text;
};

/** Print the fixes of later diagnostics (cove check --index), which are otherwise dropped. */
void set_fixes(bool enabled);

/** Whether fixes are printed, for a caller whose edits cost work to compute. */
bool fixes_enabled();

/** `text` as a field of a `fix` or index line: a backslash, a newline and a tab written `\\`, `\n` and `\t`. */
std::string escaped_field(const std::string &text);

/** The fields of a `fix` line after its kind: `title`, then the offsets of each edit's start and end and its text. */
std::string fix_fields(const std::string &title, const std::vector<Edit> &edits);

/**
 * Give the last error or warning a fix, dropped or postponed with it, as a note is: a line `fix`, the title, then the
 * offsets of each edit's start and end and its text, separated by tabs (docs/build/editor-index.md, Fixes).
 */
void fix(const std::string &title, const std::vector<Edit> &edits);

/** Report an error at a position in a file Cove does not read itself, such as a C header; no excerpt is printed. */
void error(const std::string &path, uint32_t line, uint32_t col, const std::string &message);

/** Report a warning at a position in a file Cove does not read itself, as that error does; the same warning once. */
void warning(const std::string &path, uint32_t line, uint32_t col, const std::string &message);

/** Report an error that has no source location, such as a bad command-line argument. */
void error_general(const std::string &message);

/** Report an error and throw FatalError. */
[[noreturn]] void fatal(const Loc &loc, const std::string &message);

/**
 * Report an error that stops its stage without throwing, as a name bound twice does: like a fatal one, it is the
 * stopping error unless one is kept already (stopping_error).
 */
void error_stopping(const Loc &loc, const std::string &message);

/**
 * Keep the first error counted since error_count() was `count`, if any, as the stopping error unless one counted
 * before it is kept already: for a stage that stops at any error, where it decides so.
 */
void stop_since(int count);

/** Forget the stopping error, as the check goes on past it: the bodies `cove check` recovers from. */
void forget_stopping_error();

/**
 * The error that stopped the check, as `<path>:<line>:<col>: <message>` or, without a place, `<message>`: the first,
 * in the order they were counted, of the fatal, general and error_stopping errors and those stop_since took, since the
 * start or forget_stopping_error; empty for none. An error that stops nothing, as a name holding `__` in a declaration,
 * is never it.
 */
const std::string &stopping_error();

/** Number of errors reported so far. */
int error_count();

/** Number of errors reported so far that were printed or held back while quiet: without those in unfinished text. */
int shown_error_count();

} // namespace cove
