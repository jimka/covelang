// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "support/diag.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace cove {

/** What a report knows. */
struct DiagnosticReport::State {
    /** The report around it, or null, which is in effect again once it ends. */
    State *outer = nullptr;

    /** Where the text of its diagnostics goes; null for stderr. */
    std::string *held = nullptr;

    /** The innermost scope opened in it, or null. */
    DiagnosticScope *scope = nullptr;

    bool warnings_as_errors = false;

    /** Whether fixes are printed (set_fixes). */
    bool fixes = false;

    /**
     * The first line of each error with a place, and of each warning in a file Cove does not read: one that several
     * lookups reach, such as a name a typedef lacks, or several loads or parses of one file, is reported once.
     */
    std::set<std::string> reported;

    /** What each error that was shown is about (Diagnostic::about). */
    std::set<std::vector<const void *>> known;

    /** Each counted error, in order, as `<place><message>`. */
    std::vector<std::string> errors;

    /** How many of them were not shown, in unfinished text (mark_unfinished). */
    size_t unshown = 0;

    /** Where the stopping error is in `errors` (stopping_error), or NO_ERROR. */
    size_t stopping = NO_ERROR;

    /** Each text that is not finished (mark_unfinished): its file's path and the offsets it starts and ends at. */
    std::vector<std::tuple<std::string, uint32_t, uint32_t>> unfinished;

    /** The list that took the last error or warning, and takes its notes and fixes, or null. */
    std::vector<Diagnostic> *taking = nullptr;

    /** Whether the last error or warning was printed, and its notes and fixes are, where no list took it. */
    bool shown = false;

    /** `stopping` before an error stops the check: after every error, so that the first that does comes before it. */
    static constexpr size_t NO_ERROR = SIZE_MAX;
};

namespace {

/**
 * The innermost report. A global, as error and its like are called everywhere without one; a report puts the one
 * around it back, and each thread has its own.
 */
thread_local DiagnosticReport::State *g_report = nullptr;

/** A place as a diagnostic starts with it, `<path>:<line>:<col>: `. */
std::string place_text(const std::string &path, uint32_t line, uint32_t col) {
    return path + ":" + std::to_string(line) + ":" + std::to_string(col) + ": ";
}

/** The place `d` starts with, or empty for none. */
std::string place_of(const Diagnostic &d) {
    return d.loc.file == nullptr ? d.place : place_text(d.loc.file->path, d.loc.line(), d.loc.col());
}

/** The first line of `d`, an error, warning or note: `<place>error: <message>`, `cove: ` for no place. */
std::string first_line(const Diagnostic &d) {
    constexpr std::array<std::string_view, 3> WORDS = {"error: ", "warning: ", "note: "};  // by Severity
    std::string place = place_of(d);

    return (place.empty() ? "cove: " : place).append(WORDS.at(static_cast<size_t>(d.severity))) + d.message + "\n";
}

/**
 * The source line of `loc` followed by a caret under its column, gcc style.
 *
 * Tabs before the column are copied into the caret line so the caret lines up however tabs are rendered.
 */
std::string source_excerpt(const Loc &loc) {
    constexpr size_t LINE_NUMBER_WIDTH = 5;  // as gcc pads it, so the bars line up up to line 99999
    std::string_view text = loc.file->line_text(loc.line());
    std::string number = std::to_string(loc.line());
    std::string caret;

    for (uint32_t i = 0; i + 1 < loc.col() && i < text.size(); i++) {
        caret += text[i] == '\t' ? '\t' : ' ';
    }

    return std::string(LINE_NUMBER_WIDTH - std::min(number.size(), LINE_NUMBER_WIDTH), ' ') + number + " | " +
           std::string(text) + "\n      | " + caret + "^\n";
}

/** Print `d`, without its notes, where `report`'s text goes. */
void print(const DiagnosticReport::State &report, const Diagnostic &d) {
    std::string text = d.severity == Severity::Fix ? d.message + "\n" : first_line(d);
    text += d.severity != Severity::Fix && d.loc.file != nullptr ? source_excerpt(d.loc) : "";

    if (report.held != nullptr) {
        *report.held += text;
    } else {
        std::fputs(text.c_str(), stderr);
    }
}

/** Whether `loc` is in text that is not finished, whose diagnostics are not printed (mark_unfinished). */
bool in_unfinished(const DiagnosticReport::State &report, const Loc &loc) {
    return std::ranges::any_of(report.unfinished, [&](const auto &text) {
        const auto &[path, from, to] = text;

        return loc.file != nullptr && loc.file->path == path && from <= loc.offset && loc.offset <= to;
    });
}

/** Count `d` in `report` if it is an error, or a warning that `-Werror` makes one here; whether it is to be printed. */
bool count(DiagnosticReport::State &report, Diagnostic &d) {
    bool unfinished = in_unfinished(report, d.loc);
    bool once = !d.place.empty() || (d.severity == Severity::Error && d.loc.file != nullptr);

    if (d.severity == Severity::Warning && unfinished) {
        return false;
    }

    if (d.severity == Severity::Warning && report.warnings_as_errors) {
        d.severity = Severity::Error;
        d.message += " [-Werror]";
    }

    // An error in unfinished text is not shown, so it leaves the next about the same to be.
    if ((once && !report.reported.insert(first_line(d)).second) ||
        (!d.about.empty() && !unfinished && !report.known.insert(d.about).second)) {
        return false;
    }

    if (d.severity == Severity::Error) {
        report.errors.push_back(place_of(d) + d.message);
        report.unshown += unfinished ? 1 : 0;
    }

    return !unfinished;
}

} // namespace

void report_diagnostic(Diagnostic diagnostic) {
    DiagnosticReport::State &report = *g_report;
    bool follows = diagnostic.severity >= Severity::Note && diagnostic.loc.file != nullptr;

    if (!follows) {
        report.taking = report.scope != nullptr ? report.scope->list_at(diagnostic.loc) : nullptr;
        report.shown = report.taking == nullptr && count(report, diagnostic);
    }

    if (report.taking != nullptr) {
        (follows ? report.taking->back().notes : *report.taking).push_back(std::move(diagnostic));
    } else if (report.shown) {
        print(report, diagnostic);
        std::ranges::for_each(diagnostic.notes, [&](const Diagnostic &each) { print(report, each); });
    }
}

DiagnosticScope::DiagnosticScope(std::vector<Diagnostic> &list, const Loc &from, const Loc &to)
    : _list(list), _from(from), _to(to), _outer(std::exchange(g_report->scope, this)) {}

DiagnosticScope::~DiagnosticScope() {
    g_report->scope = _outer;

    if (g_report->taking == &_list) {
        g_report->taking = nullptr;  // the list may end before the next diagnostic
    }
}

std::vector<Diagnostic> *DiagnosticScope::list_at(const Loc &loc) const {
    if (loc.file == _from.file && loc.offset >= _from.offset && loc.offset <= _to.offset) {
        return &_list;
    }

    return _outer != nullptr ? _outer->list_at(loc) : nullptr;
}

DiagnosticReport::DiagnosticReport(std::string *held) : _state(std::make_unique<State>()) {
    _state->outer = std::exchange(g_report, _state.get());
    _state->held = held;
}

DiagnosticReport::~DiagnosticReport() {
    g_report = _state->outer;
}

void error(const Loc &loc, const std::string &message, std::vector<const void *> about) {
    report_diagnostic({.severity = Severity::Error, .loc = loc, .message = message, .about = std::move(about)});
}

void warning(const Loc &loc, const std::string &message) {
    report_diagnostic({Severity::Warning, loc, message});
}

void note(const Loc &loc, const std::string &message) {
    report_diagnostic({Severity::Note, loc, message});
}

void error(const std::string &path, uint32_t line, uint32_t col, const std::string &message) {
    report_diagnostic({Severity::Error, {}, message, place_text(path, line, col)});
}

void warning(const std::string &path, uint32_t line, uint32_t col, const std::string &message) {
    report_diagnostic({Severity::Warning, {}, message, place_text(path, line, col)});
}

void set_warnings_as_errors(bool enabled) {
    g_report->warnings_as_errors = enabled;
}

void mark_unfinished(const Loc &from, const Loc &to) {
    if (g_report->scope == nullptr) {
        g_report->unfinished.emplace_back(from.file->path, from.offset, to.offset);
    }
}

void set_fixes(bool enabled) {
    g_report->fixes = enabled;
}

bool fixes_enabled() {
    return g_report->fixes;
}

std::string escaped_field(const std::string &text) {
    std::string field;

    for (char c : text) {
        field += c == '\\' ? "\\\\" : c == '\n' ? "\\n" : c == '\t' ? "\\t" : std::string_view(&c, 1);
    }

    return field;
}

std::string unescaped_field(std::string_view field) {
    std::string text(field.substr(0, field.find('\\')));  // most fields have none

    for (size_t at = text.size(); at < field.size(); ++at) {
        bool escape = field[at] == '\\' && at + 1 < field.size();
        char c = field[at += escape ? 1 : 0];
        text += escape && c == 'n' ? '\n' : escape && c == 't' ? '\t' : c;
    }

    return text;
}

std::string fix_fields(const std::string &title, const std::vector<Edit> &edits) {
    std::string line = escaped_field(title);

    for (const Edit &edit : edits) {
        line += '\t' + std::to_string(edit.at.offset) + '\t' + std::to_string(edit.at.offset + edit.length) + '\t' +
                escaped_field(edit.text);
    }

    return line;
}

void fix(const std::string &title, const std::vector<Edit> &edits) {
    if (g_report->fixes && !edits.empty()) {
        report_diagnostic({Severity::Fix, edits.front().at, "fix\t" + fix_fields(title, edits)});
    }
}

void error_general(const std::string &message) {
    error_stopping(Loc{}, message);
}

void fatal(const Loc &loc, const std::string &message) {
    error_stopping(loc, message);

    throw FatalError{};
}

void error_stopping(const Loc &loc, const std::string &message) {
    error(loc, message);

    // Found by its text, as it may repeat an error that stopped nothing, as report_missing's.
    if (g_report->taking == nullptr && g_report->stopping == DiagnosticReport::State::NO_ERROR) {
        const std::vector<std::string> &errors = g_report->errors;
        std::string text = place_of({Severity::Error, loc, message}) + message;
        g_report->stopping = static_cast<size_t>(std::ranges::find(errors, text) - errors.begin());
    }
}

void stop_since(int count) {
    auto at = static_cast<size_t>(count);

    // The stage's first error, also in place of a later one kept as it was reported, as a fatal error after it.
    if (at < g_report->errors.size()) {
        g_report->stopping = std::min(g_report->stopping, at);
    }
}

void forget_stopping_error() {
    g_report->stopping = DiagnosticReport::State::NO_ERROR;
}

std::string stopping_error() {
    return g_report->stopping < g_report->errors.size() ? g_report->errors[g_report->stopping] : "";
}

int error_count() {
    return static_cast<int>(g_report->errors.size());
}

int shown_error_count() {
    return static_cast<int>(g_report->errors.size() - g_report->unshown);
}

} // namespace cove
