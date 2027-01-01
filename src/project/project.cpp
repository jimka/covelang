// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "project/project.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <map>
#include <string_view>

#include "support/diag.h"
#include "support/source.h"

namespace fs = std::filesystem;

namespace cove {

namespace {

constexpr const char *EXPECTED_LINE = "expected '[section]' or 'key = value'";

/** The prefix of a `[pkg.<name>]` section header. */
constexpr std::string_view PKG_SECTION_PREFIX = "pkg.";

/**
 * The value of `key = value`. A string is one item with `is_list` false; `true` or `false` is one item with `is_bool`
 * true.
 */
struct Value {
    bool is_list = false;
    bool is_bool = false;
    std::vector<std::string> items;
};

/** Remove spaces and tabs from the start of `text`. */
void skip_blanks(std::string_view &text) {
    while (!text.empty() && (text[0] == ' ' || text[0] == '\t')) {
        text.remove_prefix(1);
    }
}

/** True if `text` holds nothing but blanks and a `# comment`. */
bool at_line_end(std::string_view text) {
    skip_blanks(text);

    return text.empty() || text[0] == '#';
}

/**
 * Read a `"string"` with the escapes `\"` and `\\`.
 *
 * @param text - starts at the opening quote; advanced past the closing one.
 * @param out - receives the string's contents.
 * @returns an error message, or "" on success.
 */
std::string read_string(std::string_view &text, std::string &out) {
    text.remove_prefix(1);

    while (!text.empty()) {
        char c = text[0];
        text.remove_prefix(1);

        if (c == '"') {
            return "";
        }

        if (c == '\\' && !text.empty()) {
            if (text[0] != '"' && text[0] != '\\') {
                return std::string("unknown escape '\\") + text[0] + "'; only \\\" and \\\\ are allowed";
            }

            c = text[0];
            text.remove_prefix(1);
        }

        out += c;
    }

    return "missing closing '\"'";
}

/**
 * Read the value after `=`: a string, a single-line list of strings, which may end with a comma, or a bare `true` or
 * `false`.
 *
 * @param text - the rest of the line after `=`; advanced past the value.
 * @param value - receives the string, the list, or `true` or `false`.
 * @returns an error message, or "" on success.
 */
std::string read_value(std::string_view &text, Value &value) {
    skip_blanks(text);

    // A bare `true` or `false`, the only value that is not a string or a list.
    for (std::string_view word : {"true", "false"}) {
        if (text.starts_with(word)) {
            text.remove_prefix(word.size());
            value.is_bool = true;
            value.items = {std::string(word)};

            return "";
        }
    }

    value.is_list = !text.empty() && text[0] == '[';

    if (value.is_list) {
        text.remove_prefix(1);
        skip_blanks(text);
    }

    while (true) {
        // An empty list, or the end of a list after a trailing comma, as TOML allows.
        if (value.is_list && !text.empty() && text[0] == ']') {
            text.remove_prefix(1);

            return "";
        }

        if (text.empty() || text[0] != '"') {
            return value.is_list ? "expected a \"string\" in the list"
                                 : "expected a \"string\", a [list], true or false after '='";
        }

        std::string message = read_string(text, value.items.emplace_back());
        skip_blanks(text);

        if (!message.empty() || !value.is_list) {
            return message;
        }

        if (text.empty() || (text[0] != ',' && text[0] != ']')) {
            return "expected ',' or ']' in the list";
        }

        char separator = text[0];
        text.remove_prefix(1);
        skip_blanks(text);

        if (separator == ']') {
            return "";
        }
    }
}

/** The package a `[pkg.<name>]` or `[pkg."<name>"]` section is for, or "" for any other section. */
std::string package_name(const std::string &section) {
    if (!section.starts_with(PKG_SECTION_PREFIX)) {
        return "";
    }

    std::string name = section.substr(PKG_SECTION_PREFIX.size());
    bool quoted = name.size() >= 2 && name.front() == '"' && name.back() == '"';

    return quoted ? name.substr(1, name.size() - 2) : name;
}

/**
 * Store `key = value` from `[section]` in the project.
 *
 * @param section - the current section, "" before the first header.
 * @returns an error message, or "" on success.
 */
std::string apply_key(const std::string &section, const std::string &key, const Value &value, Project &project) {
    std::map<std::string, std::string *> strings = {
        {"project.name", &project.name}, {"build.c_visibility", &project.c_visibility}};

    std::map<std::string, std::vector<std::string> *> lists = {
        {"build.cflags", &project.cflags},          {"build.ldflags", &project.ldflags},
        {"build.libs", &project.libs},              {"profile.debug.cflags", &project.debug.cflags},
        {"profile.debug.ldflags", &project.debug.ldflags}, {"profile.release.cflags", &project.release.cflags},
        {"profile.release.ldflags", &project.release.ldflags}};

    std::map<std::string, bool *> bools = {{"profile.debug.lto", &project.debug.lto},
                                           {"profile.debug.asserts", &project.debug.asserts},
                                           {"profile.debug.debug_info", &project.debug.debug_info},
                                           {"profile.release.lto", &project.release.lto},
                                           {"profile.release.asserts", &project.release.asserts},
                                           {"profile.release.debug_info", &project.release.debug_info},
                                           {"build.warn_c_names", &project.warn_c_names},
                                           {"build.warn_unused_imports", &project.warn_unused_imports},
                                           {"build.warn_missing_docs", &project.warn_missing_docs}};

    std::string package = package_name(section);

    if (!package.empty()) {
        lists[section + ".cflags"] = &project.packages[package].cflags;
        lists[section + ".ldflags"] = &project.packages[package].ldflags;
    }

    std::string path = section + "." + key;

    if (section.empty()) {
        return "'" + key + "' must come after a section header such as [project]";
    }

    // A project that names a compiler expects its output, so the setting is an error rather than ignored.
    if (path == "build.cc") {
        return "'cc' is no longer a setting: Cove builds with the clang of the LLVM installation its libclang comes "
               "from (docs/build.md)";
    }

    if (bools.contains(path) && !value.is_bool) {
        return "'" + key + "' must be true or false";
    }

    if (bools.contains(path)) {
        *bools[path] = value.items[0] == "true";

        return "";
    }

    if (strings.contains(path) && (value.is_list || value.is_bool)) {
        return "'" + key + "' must be a string, like \"text\"";
    }

    if (strings.contains(path)) {
        *strings[path] = value.items[0];

        if (path == "build.c_visibility" && value.items[0] != "strict" && value.items[0] != "transitive") {
            return "'c_visibility' must be \"strict\" or \"transitive\"";
        }

        return path == "project.name" ? project_name_error(project.name) : "";
    }

    if (!lists.contains(path)) {
        return "unknown key '" + key + "' in [" + section + "]";
    }

    if (!value.is_list) {
        return "'" + key + "' must be a list of strings, like [\"-Wall\"]";
    }

    *lists[path] = value.items;

    return "";
}

/**
 * Read one line of cove.project: blank, a comment, `[section]` or `key = value`.
 *
 * @param line - one line of the file, without its newline.
 * @param section - the current section; a header line changes it.
 * @param project - receives the setting a `key = value` line gives.
 * @returns an error message, or "" on success.
 */
std::string read_line(std::string_view line, std::string &section, Project &project) {
    skip_blanks(line);

    if (at_line_end(line)) {
        return "";
    }

    if (line[0] == '[') {
        size_t close = line.find(']');

        if (close == std::string_view::npos || !at_line_end(line.substr(close + 1))) {
            return EXPECTED_LINE;
        }

        section = line.substr(1, close - 1);
        std::string package = package_name(section);

        bool known = section == "project" || section == "build" || section == "profile.debug" ||
                     section == "profile.release" || !package.empty();

        if (!package.empty()) {
            project.packages.try_emplace(package);
        }

        return known ? "" : "unknown section [" + section + "]; the sections are [project], [build], " +
                                "[profile.debug], [profile.release] and [pkg.<name>]";
    }

    size_t equals = line.find('=');
    std::string_view key = line.substr(0, equals);
    key = key.substr(0, key.find_last_not_of(" \t") + 1);

    if (equals == std::string_view::npos || key.empty()) {
        return EXPECTED_LINE;
    }

    std::string_view rest = line.substr(equals + 1);
    Value value;
    std::string message = read_value(rest, value);

    if (message.empty() && !at_line_end(rest)) {
        message = "unexpected text after the value";
    }

    return message.empty() ? apply_key(section, std::string(key), value, project) : message;
}

} // namespace

std::string find_project_dir() {
    std::error_code ec;

    for (fs::path dir = fs::current_path(ec); !dir.empty(); dir = dir.parent_path()) {
        if (fs::is_regular_file(dir / PROJECT_FILE, ec)) {
            return dir.string();
        }

        if (dir == dir.parent_path()) {
            break;
        }
    }

    return "";
}

bool load_project(Project &project) {
    std::unique_ptr<SourceFile> file = load_source(PROJECT_FILE);

    if (file == nullptr) {
        error_general(unreadable_source(PROJECT_FILE, PROJECT_FILE));

        return false;
    }

    if (file->text.find('\r') != std::string::npos) {
        error_general(std::string("'") + PROJECT_FILE +
                      "' contains a carriage return; it must use LF line endings, not CRLF");

        return false;
    }

    std::string section;

    for (uint32_t line = 1; line <= file->line_starts.size(); line++) {
        std::string message = read_line(file->line_text(line), section, project);

        if (!message.empty()) {
            error_general(std::string(PROJECT_FILE) + ":" + std::to_string(line) + ": " + message);

            return false;
        }
    }

    if (project.name.empty()) {
        error_general(std::string(PROJECT_FILE) + ": missing 'name' in [project]");

        return false;
    }

    return true;
}

std::string project_name_error(const std::string &name) {
    bool valid_chars = std::all_of(name.begin(), name.end(), [](char c) {
        return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_' || c == '-';
    });

    // build/<profile>/ also holds the directories c/ (generated C) and obj/ (object files, incremental-builds.md).
    if (!name.empty() && valid_chars && name != "c" && name != "obj") {
        return "";
    }

    return "'" + name + "' cannot be a project name; use letters, digits, '_' and '-', and not 'c' or 'obj'";
}

} // namespace cove
