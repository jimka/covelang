// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "support/source.h"

namespace cove {

/** Thrown after a fatal diagnostic to abandon work on the current file. The diagnostic is already reported. */
struct FatalError {};

/** Report an error at a source location; `about` as Diagnostic::about. */
void error(const Loc &loc, const std::string &message, std::vector<const void *> about = {});

/** Report a warning at a source location. */
void warning(const Loc &loc, const std::string &message);

/**
 * Report later warnings as errors (`-Werror`, spec 6): they print as errors with " [-Werror]" appended and count in
 * error_count().
 */
void set_warnings_as_errors(bool enabled);

/** What a diagnostic is; a fix, and a note with a place, belong to the error or warning before them. */
enum class Severity : uint8_t { Error, Warning, Note, Fix };

/** One diagnostic, as error and its like make it. */
struct Diagnostic {
    Severity severity = Severity::Error;
    Loc loc;
    std::string message;  // a fix's is its line (fix)
    std::string place{};  // `<path>:<line>:<col>: ` in a file Cove does not read, as a C header; `loc` then has no file

    /** An error's or warning's notes and fixes, in order, while a list holds it. */
    std::vector<Diagnostic> notes{};

    /** What an error is about, where one is enough wherever else it comes up: a type and the trait it lacks. */
    std::vector<const void *> about{};
};

/** Report `diagnostic` with its notes, as error and its like do: to the scope that covers its place, or the report. */
void report_diagnostic(Diagnostic diagnostic);

/**
 * While it lives, `list` takes each error and warning at a place of a file's text from `from` to `to`, with its notes
 * and fixes, uncounted: for a check whose outcome is not known yet, or is only asked for. Its owner drops the list or
 * reports it later (report_diagnostic). Of nested scopes that cover a place, the innermost takes it; what none covers,
 * and what has no place in a file Cove reads, goes to the report.
 */
class DiagnosticScope {
public:
    DiagnosticScope(std::vector<Diagnostic> &list, const Loc &from, const Loc &to);
    ~DiagnosticScope();
    DiagnosticScope(const DiagnosticScope &) = delete;
    DiagnosticScope &operator=(const DiagnosticScope &) = delete;

    /** The list that takes a diagnostic at `loc`, this scope's or one's around it, or null for none. */
    std::vector<Diagnostic> *list_at(const Loc &loc) const;

private:
    std::vector<Diagnostic> &_list;
    Loc _from;
    Loc _to;
    DiagnosticScope *_outer;  // the scope in effect around this one, or null
};

/**
 * What diagnostics go to while it lives, in place of the report around it: it prints each as it comes, so that what
 * goes to stderr is there if cove ends early, counts the errors, and leaves out what is repeated or in unfinished
 * text. The settings and questions below are the innermost report's; a new one has no setting on and nothing counted.
 * Each thread needs one.
 */
class DiagnosticReport {
public:
    /** @param held - receives the diagnostics' text, which is then not printed on stderr, if not null. */
    explicit DiagnosticReport(std::string *held = nullptr);
    ~DiagnosticReport();
    DiagnosticReport(const DiagnosticReport &) = delete;
    DiagnosticReport &operator=(const DiagnosticReport &) = delete;

    struct State;

private:
    std::unique_ptr<State> _state;
};

/**
 * Count later errors from `from` to `to` without printing them, nor warnings there: an error printed already says that
 * this text is not finished, and what a check finds wrong with it may be only what is missing. Nothing in a
 * DiagnosticScope, as that error is not printed then: the parser tries a reading it may drop.
 */
void mark_unfinished(const Loc &from, const Loc &to);

/** Report a note that adds context to the previous diagnostic, or, without a place, one that stands alone. */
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

/** The text that escaped_field wrote as `field`. */
std::string unescaped_field(std::string_view field);

/** The fields of a `fix` line after its kind: `title`, then the offsets of each edit's start and end and its text. */
std::string fix_fields(const std::string &title, const std::vector<Edit> &edits);

/**
 * Give the last error or warning a fix, dropped or kept with it, as a note is: a line `fix`, the title, then the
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
 * report's start or forget_stopping_error; empty for none. An error that stops nothing, as a name holding `__` in a
 * declaration, is never it.
 */
std::string stopping_error();

/** Number of errors reported so far. */
int error_count();

/** Number of errors reported so far that were printed or held (DiagnosticReport): without those in unfinished text. */
int shown_error_count();

} // namespace cove
