// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "support/diag.h"

#include <cstdio>
#include <set>
#include <string_view>
#include <tuple>

namespace cove {

namespace {

int g_error_count = 0;
bool g_warnings_as_errors = false;

/** Each error reported, by place and message: one that several lookups reach, such as a name a typedef lacks, once. */
std::set<std::tuple<const SourceFile *, uint32_t, std::string>> g_reported;

/** Whether the last diagnostic other than a note was a repeated error, whose notes are left out with it. */
bool g_repeated = false;

/**
 * Print the source line of `loc` followed by a caret under its column, gcc style.
 *
 * Tabs before the column are copied into the caret line so the caret lines up however tabs are rendered.
 */
void print_source_excerpt(const Loc &loc) {
    std::string_view text = loc.file->line_text(loc.line);
    std::string caret;

    for (uint32_t i = 0; i + 1 < loc.col && i < text.size(); i++) {
        caret += text[i] == '\t' ? '\t' : ' ';
    }

    std::fprintf(stderr, "%5u | %.*s\n", loc.line, static_cast<int>(text.size()), text.data());
    std::fprintf(stderr, "      | %s^\n", caret.c_str());
}

/** Print one diagnostic with an optional location and source excerpt. */
void report(const char *severity, const Loc &loc, const std::string &message) {
    if (loc.file == nullptr) {
        std::fprintf(stderr, "cove: %s: %s\n", severity, message.c_str());

        return;
    }

    std::fprintf(stderr, "%s:%u:%u: %s: %s\n", loc.file->path.c_str(), loc.line, loc.col, severity, message.c_str());
    print_source_excerpt(loc);
}

} // namespace

void error(const Loc &loc, const std::string &message) {
    g_repeated = loc.file != nullptr && !g_reported.emplace(loc.file, loc.offset, message).second;

    if (g_repeated) {
        return;
    }

    g_error_count++;
    report("error", loc, message);
}

void error(const std::string &path, uint32_t line, uint32_t col, const std::string &message) {
    g_repeated = false;
    g_error_count++;
    std::fprintf(stderr, "%s:%u:%u: error: %s\n", path.c_str(), line, col, message.c_str());
}

void set_warnings_as_errors(bool enabled) {
    g_warnings_as_errors = enabled;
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
