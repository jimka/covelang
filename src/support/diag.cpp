// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "support/diag.h"

#include <algorithm>
#include <cstdio>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace cove {

namespace {

int g_error_count = 0;

/** How many of them were not shown, in unfinished text (mark_unfinished). */
int g_unshown_count = 0;

bool g_warnings_as_errors = false;

/** Whether fixes are printed (set_fixes). */
bool g_fixes = false;

/** Whether diagnostics are held back instead of printed, while `cove query` runs its checks. */
bool g_quiet = false;

/** The text of the diagnostics held back while quiet, until take_held_diagnostics. */
std::string g_held;

/**
 * Each error reported, by its file's path, offset and message: one that several lookups reach, such as a name a typedef
 * lacks, or two loads of one file, as cove test's scan of the files it does not test makes, once.
 */
std::set<std::tuple<std::string, uint32_t, std::string>> g_reported;

/**
 * Each warning and error reported at a path and line, by place and message, an error's with `error: ` before it: one
 * that several runs reach, once.
 */
std::set<std::tuple<std::string, uint32_t, uint32_t, std::string>> g_reported_at_paths;

/** Which errors and warnings, with their notes, are postponed (postpone_diagnostics). */
Postponement g_postponed;

/** Whether the last error or warning was postponed, so that its notes and fixes are too. */
bool g_postponed_last = false;

/** Each text that is not finished (mark_unfinished): its file's path and the offsets it starts and ends at. */
std::vector<std::tuple<std::string, uint32_t, uint32_t>> g_unfinished;

/** Whether the last diagnostic but a note was left out, repeated or in unfinished text; its notes and fixes are too. */
bool g_repeated = false;

/** The first error that stopped its stage (stopping_error), or empty. */
std::string g_stopping;

/** Each counted error, in order, as `<place><message>`, which stop_since takes the stopping error from. */
std::vector<std::string> g_counted;

/** Where the stopping error is, or would be, in g_counted, so that stop_since can take an earlier one. */
size_t g_stopping_at = 0;

/**
 * Keep the error at `place`, `<path>:<line>:<col>: ` or empty, as the stopping error, unless one is kept already; the
 * error about to be counted, as fatal and error_stopping report theirs after this.
 */
void stop_at(const std::string &place, const std::string &message) {
    if (g_stopping.empty() && g_postponed.into == nullptr) {  // a postponed error stops nothing yet
        g_stopping = place + message;
        g_stopping_at = g_counted.size();
    }
}

/** Count an error at `place`, for stop_since. */
void count_error(const std::string &place, const std::string &message) {
    g_counted.push_back(place + message);
    g_error_count++;
}

/** `loc`'s place as a diagnostic starts with it, `<path>:<line>:<col>: `, or empty for none. */
std::string place_of(const Loc &loc) {
    return loc.file == nullptr ? ""
                               : loc.file->path + ":" + std::to_string(loc.line) + ":" + std::to_string(loc.col) + ": ";
}

/** Print `text` on stderr, or hold it back while quiet. */
void emit(const std::string &text) {
    if (g_quiet) {
        g_held += text;
    } else {
        std::fputs(text.c_str(), stderr);
    }
}

/**
 * The source line of `loc` followed by a caret under its column, gcc style.
 *
 * Tabs before the column are copied into the caret line so the caret lines up however tabs are rendered.
 */
std::string source_excerpt(const Loc &loc) {
    constexpr size_t LINE_NUMBER_WIDTH = 5;  // as gcc pads it, so the bars line up up to line 99999
    std::string_view text = loc.file->line_text(loc.line);
    std::string number = std::to_string(loc.line);
    std::string caret;

    for (uint32_t i = 0; i + 1 < loc.col && i < text.size(); i++) {
        caret += text[i] == '\t' ? '\t' : ' ';
    }

    return std::string(LINE_NUMBER_WIDTH - std::min(number.size(), LINE_NUMBER_WIDTH), ' ') + number + " | " +
           std::string(text) + "\n      | " + caret + "^\n";
}

void print_fix(const Loc &loc, const std::string &line);

/** Postpone what `report` gives, at a place g_postponed covers, or a note or fix of one postponed; true if so. */
bool postponed(void (*report)(const Loc &, const std::string &), const Loc &loc, const std::string &message) {
    const Loc &from = g_postponed.from;
    bool covered = loc.file == from.file && loc.offset >= from.offset && loc.offset <= g_postponed.to.offset;
    bool follows = report == &note || report == &print_fix;
    g_postponed_last = g_postponed.into != nullptr && (follows ? g_postponed_last : covered);

    if (g_postponed_last) {
        g_postponed.into->push_back({.report = report, .loc = loc, .message = message});
    }

    return g_postponed_last;
}

/** Print the encoded `line` of a fix; PostponedDiagnostic::report for one that was postponed. */
void print_fix(const Loc &loc, const std::string &line) {
    if (!postponed(&print_fix, loc, line) && !g_repeated) {
        emit(line);
    }
}

/** Whether `loc` is in text that is not finished, whose diagnostics are not printed (mark_unfinished). */
bool in_unfinished(const Loc &loc) {
    return std::ranges::any_of(g_unfinished, [&](const auto &text) {
        const auto &[path, from, to] = text;

        return loc.file != nullptr && loc.file->path == path && from <= loc.offset && loc.offset <= to;
    });
}

/** Print one diagnostic with an optional location and source excerpt. */
void report(const char *severity, const Loc &loc, const std::string &message) {
    if (loc.file == nullptr) {
        emit(std::string("cove: ") + severity + ": " + message + "\n");

        return;
    }

    emit(place_of(loc) + severity + ": " + message + "\n" + source_excerpt(loc));
}

} // namespace

void error(const Loc &loc, const std::string &message) {
    if (postponed(&error, loc, message)) {
        return;
    }

    g_repeated = loc.file != nullptr && !g_reported.emplace(loc.file->path, loc.offset, message).second;

    if (g_repeated) {
        return;
    }

    count_error(place_of(loc), message);
    g_repeated = in_unfinished(loc);

    if (g_repeated) {
        g_unshown_count++;
    } else {
        report("error", loc, message);
    }
}

void error(const std::string &path, uint32_t line, uint32_t col, const std::string &message) {
    g_repeated = !g_reported_at_paths.emplace(path, line, col, "error: " + message).second;

    if (g_repeated) {
        return;
    }

    std::string place = path + ":" + std::to_string(line) + ":" + std::to_string(col) + ": ";

    count_error(place, message);
    emit(place + "error: " + message + "\n");
}

void warning(const std::string &path, uint32_t line, uint32_t col, const std::string &message) {
    g_repeated = !g_reported_at_paths.emplace(path, line, col, message).second;

    if (g_repeated) {
        return;
    }

    std::string place = path + ":" + std::to_string(line) + ":" + std::to_string(col) + ": ";

    if (g_warnings_as_errors) {
        count_error(place, message + " [-Werror]");
    }

    emit(place + (g_warnings_as_errors ? "error: " + message + " [-Werror]\n" : "warning: " + message + "\n"));
}

void set_warnings_as_errors(bool enabled) {
    g_warnings_as_errors = enabled;
}

void set_diagnostics_quiet(bool quiet) {
    g_quiet = quiet;
}

void forget_reported_errors() {
    g_reported.clear();
    g_unfinished.clear();
    g_reported_at_paths.clear();
}

void mark_unfinished(const Loc &from, const Loc &to) {
    if (g_postponed.into == nullptr) {
        g_unfinished.emplace_back(from.file->path, from.offset, to.offset);
    }
}

std::string take_held_diagnostics() {
    return std::exchange(g_held, {});
}

Postponement postpone_diagnostics(const Postponement &postponement) {
    return std::exchange(g_postponed, postponement);
}

void warning(const Loc &loc, const std::string &message) {
    if (postponed(&warning, loc, message)) {
        return;
    }

    g_repeated = in_unfinished(loc);

    if (g_repeated) {
        return;
    }

    if (g_warnings_as_errors) {
        count_error(place_of(loc), message + " [-Werror]");
        report("error", loc, message + " [-Werror]");

        return;
    }

    report("warning", loc, message);
}

void note(const Loc &loc, const std::string &message) {
    if (postponed(&note, loc, message) || g_repeated) {
        return;
    }

    report("note", loc, message);
}

void set_fixes(bool enabled) {
    g_fixes = enabled;
}

bool fixes_enabled() {
    return g_fixes;
}

std::string escaped_field(const std::string &text) {
    std::string field;

    for (char c : text) {
        field += c == '\\' ? "\\\\" : c == '\n' ? "\\n" : c == '\t' ? "\\t" : std::string_view(&c, 1);
    }

    return field;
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
    if (g_fixes && !edits.empty()) {
        print_fix(edits.front().at, "fix\t" + fix_fields(title, edits) + '\n');
    }
}

void error_general(const std::string &message) {
    g_repeated = false;
    stop_at("", message);
    count_error("", message);
    report("error", Loc{}, message);
}

void fatal(const Loc &loc, const std::string &message) {
    error_stopping(loc, message);

    throw FatalError{};
}

void error_stopping(const Loc &loc, const std::string &message) {
    stop_at(place_of(loc), message);  // also when it repeats an error that stopped nothing, as report_missing's
    error(loc, message);
}

void stop_since(int count) {
    auto at = static_cast<size_t>(count);

    // The stage's first error, also in place of a later one kept as it was reported, as a fatal error after it.
    if (at < g_counted.size() && (g_stopping.empty() || at < g_stopping_at)) {
        g_stopping = g_counted[at];
        g_stopping_at = at;
    }
}

void forget_stopping_error() {
    g_stopping.clear();
}

const std::string &stopping_error() {
    return g_stopping;
}

int error_count() {
    return g_error_count;
}

int shown_error_count() {
    return g_error_count - g_unshown_count;
}

} // namespace cove
