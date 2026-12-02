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

namespace cove {

namespace {

int g_error_count = 0;
bool g_warnings_as_errors = false;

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

/** Whether the last diagnostic other than a note was a repeated error, whose notes are left out with it. */
bool g_repeated = false;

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

/** Print one diagnostic with an optional location and source excerpt. */
void report(const char *severity, const Loc &loc, const std::string &message) {
    if (loc.file == nullptr) {
        emit(std::string("cove: ") + severity + ": " + message + "\n");

        return;
    }

    emit(loc.file->path + ":" + std::to_string(loc.line) + ":" + std::to_string(loc.col) + ": " + severity + ": " +
         message + "\n" + source_excerpt(loc));
}

} // namespace

void error(const Loc &loc, const std::string &message) {
    g_repeated = loc.file != nullptr && !g_reported.emplace(loc.file->path, loc.offset, message).second;

    if (g_repeated) {
        return;
    }

    g_error_count++;
    report("error", loc, message);
}

void error(const std::string &path, uint32_t line, uint32_t col, const std::string &message) {
    g_repeated = !g_reported_at_paths.emplace(path, line, col, "error: " + message).second;

    if (g_repeated) {
        return;
    }

    g_error_count++;
    emit(path + ":" + std::to_string(line) + ":" + std::to_string(col) + ": error: " + message + "\n");
}

void warning(const std::string &path, uint32_t line, uint32_t col, const std::string &message) {
    g_repeated = !g_reported_at_paths.emplace(path, line, col, message).second;

    if (g_repeated) {
        return;
    }

    std::string place = path + ":" + std::to_string(line) + ":" + std::to_string(col) + ": ";
    g_error_count += g_warnings_as_errors ? 1 : 0;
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
    g_reported_at_paths.clear();
}

std::string take_held_diagnostics() {
    return std::exchange(g_held, {});
}

void warning(const Loc &loc, const std::string &message) {
    g_repeated = false;

    if (g_warnings_as_errors) {
        g_error_count++;
        report("error", loc, message + " [-Werror]");

        return;
    }

    report("warning", loc, message);
}

void note(const Loc &loc, const std::string &message) {
    if (g_repeated) {
        return;
    }

    report("note", loc, message);
}

void error_general(const std::string &message) {
    g_repeated = false;
    g_error_count++;
    report("error", Loc{}, message);
}

void fatal(const Loc &loc, const std::string &message) {
    error(loc, message);

    throw FatalError{};
}

int error_count() {
    return g_error_count;
}

} // namespace cove
