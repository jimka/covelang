// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "sema/c_reader.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <ranges>

namespace cove {

namespace {

/** The directories clang searches for a system's headers after all others, for what a header installed later changes. */
constexpr auto SYSTEM_DIRS = std::to_array<std::string_view>({"/usr/local/include", "/usr/include"});

/** `text` without the line breaks a `\` joins, as clang removes them: a `\`, blanks, then `\n`, `\r` or both. */
std::string unspliced(std::string_view text) {
    std::string out;
    size_t from = 0;

    for (size_t at = text.find('\\'); at != std::string_view::npos; at = text.find('\\', at + 1)) {
        size_t end = std::min(text.find_first_not_of(" \t\f\v", at + 1), text.size());

        if (end < text.size() && (text[end] == '\n' || text[end] == '\r')) {
            out += text.substr(from, at - from);
            from = end + (text.substr(end, 2) == "\r\n" || text.substr(end, 2) == "\n\r" ? 2 : 1);
            at = from - 1;
        }
    }

    return out += text.substr(from);
}

} // namespace

std::vector<std::string> include_dirs(const std::vector<std::string> &cflags) {
    std::vector<std::string> dirs;

    for (size_t i = 0; i < cflags.size(); ++i) {
        if (cflags[i] == "-I" && i + 1 < cflags.size()) {
            dirs.push_back(cflags[++i]);
        } else if (cflags[i].starts_with("-I") && cflags[i].size() > 2) {
            dirs.push_back(cflags[i].substr(2));
        }
    }

    return dirs;
}

std::string directory_of(const std::string &path) {
    std::string parent = std::filesystem::path(path).parent_path().string();

    return parent.empty() ? "." : parent;
}

bool tested_names(std::string_view text, const std::string &dir, std::set<Look> &out) {
    constexpr std::array<std::string_view, 4> UNTOLD = {"__has_embed", "embed", "dependency", "include_alias"};
    constexpr std::array<std::string_view, 4> ASKS = {"ifdef", "ifndef", "elifdef", "elifndef"};
    constexpr size_t NONE = std::string_view::npos;
    constexpr const char *BLANKS = " \t\f\v";
    auto in_word = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; };
    auto bare = [](std::string_view s) {  // without the blanks around it
        size_t from = std::min(s.find_first_not_of(BLANKS), s.size());
        return s.substr(from, s.find_last_not_of(BLANKS) + 1 - from);
    };
    // One side of a `##` that forms a test word, `__has_` or `_has_include`: the longer, as glibc spells `__` too.
    auto pasted = [](std::string_view word) {
        return word.size() >= 4 && word != "__has_include" && word != "__has_include_next" &&
               std::min(std::string_view("__has_include_next").find(word), std::string_view("__has_embed").find(word)) < 4;
    };
    // A byte that can be part of a macro's name, or a blank, that this scan does not read as one.
    auto unread = [](unsigned char c) {
        return c == '$' || c == '\\' || c >= 0x80 || (c < ' ' && c != '\t' && c != '\f' && c != '\v');
    };
    std::string flat = unspliced(text);

    if (flat.find("?\?/") != NONE) {
        return false;
    }

    for (std::string_view rest = flat; !rest.empty();) {
        std::string_view line = rest.substr(0, std::min(rest.find_first_of("\n\r"), rest.size()));
        rest.remove_prefix(std::min(line.size() + 1, rest.size()));
        std::string_view kind;      // the directive's name, `if` of `#if`; empty on a line that is none
        std::string_view previous;  // the word before
        bool called = false;        // a word before opens a macro's arguments
        size_t last = 0;            // where the word before ends

        for (size_t at = 0; at < line.size(); ++at) {
            if (!in_word(line[at])) {
                continue;
            }

            auto end = static_cast<size_t>(std::find_if_not(line.begin() + at, line.end(), in_word) - line.begin());
            std::string_view word = line.substr(at, end - at);
            bool test = word == "__has_include" || word == "__has_include_next";
            std::string_view gap = bare(line.substr(last, at - last));
            std::string_view after = bare(line.substr(end));
            // A plain test's `("name")` or `(<name>)`.
            size_t open = after.starts_with('(') ? after.find_first_not_of(BLANKS, 1) : NONE;
            char quote = open == NONE ? '\0' : after[open];
            size_t close = quote == '"' || quote == '<' ? after.find(quote == '<' ? '>' : '"', open + 1) : NONE;
            std::string_view name = close == NONE ? "" : after.substr(open + 1, close - open - 1);
            bool plain = close != NONE && bare(after.substr(close + 1)).starts_with(')') && !name.empty() &&
                         !name.starts_with('/') && name.find_first_of("'\"\\?") == NONE && name.find("//") == NONE &&
                         name.find("/*") == NONE;
            bool conditional = kind == "if" || kind == "elif";  // where `defined` is read, and a test made
            bool asked = std::ranges::find(ASKS, kind) != ASKS.end() ||
                         (conditional && !called && previous == "defined" && (gap.empty() || gap == "("));

            // Before a test, a `*/` can end a comment that continues a directive from the line before.
            std::string_view before = line.substr(0, at);
            bool odd = before.find("*/") != NONE || std::ranges::any_of(before, unread);

            if (std::ranges::find(UNTOLD, word) != UNTOLD.end() || pasted(word) || (test && odd)) {
                return false;
            } else if (last == 0 && gap == "#") {
                kind = word;
            } else if (test && !asked) {
                if (!conditional || called || !plain) {
                    return false;
                }

                out.emplace(dir, name);
            } else {
                called = called || (word != "defined" && !test && (after.starts_with('(') || after.starts_with('/')));
            }

            previous = word;
            last = end;
            at = end;
        }
    }

    return true;
}

/**
 * Note the text libclang read of `file`, which `unit` read, not the file as it is now, which may have been edited since
 * (note_read), and add the names it tests with `__has_include` to its lookups; once a run per file.
 */
void HeaderReader::note_contents(CXTranslationUnit unit, CXFile file) {
    std::string name = take(clang_getFileName(file));

    if (!_noted.insert(name).second) {
        return;
    }

    size_t size = 0;
    const char *text = clang_getFileContents(unit, file, &size);
    std::string_view contents = text == nullptr ? "" : std::string_view(text, size);
    bool first = text != nullptr && note_read(name, contents);

    // A file edited since the run first read it would give the cache one text's names under the other's digest.
    if (!tested_names(contents, directory_of(name), _looks[name]) || !first) {
        _unknown_lookups.insert(name);
    }
}

/**
 * The lookups of a C file, `lines`, whose parse read `record.files`: the `#include` and `__has_include` lookups of each
 * of its files and of the `-include` flags, a lookup from no directory per header line, and `assert.h`'s when it has a
 * system `assert`.
 */
std::set<Look> HeaderReader::looks_of(const std::vector<CHeaderLine> &lines, const ContextRecord &record) const {
    std::set<Look> looks = _looks.at("");  // the `-include` flags', which note_unit makes

    for (const std::string &file : record.files | std::views::keys) {
        if (auto found = _looks.find(file); found != _looks.end()) {
            looks.insert(found->second.begin(), found->second.end());
        }
    }

    for (const CHeaderLine &line : lines) {
        looks.emplace("", line.import->header);
    }

    if (record.asserts) {
        looks.emplace("", "assert.h");
    }

    return looks;
}

/** CReader::lookups. */
std::string HeaderReader::lookups() const {
    std::set<Look> looks;
    std::string text = std::to_string(_include_dirs.size() + SYSTEM_DIRS.size());

    for (const std::set<Look> &noted : _looks | std::views::values) {
        looks.insert(noted.begin(), noted.end());
    }

    for (const ContextRecord &record : _records | std::views::values) {
        looks.insert(record.looks.begin(), record.looks.end());
    }

    for (const auto &module : _program.modules) {
        for (const Import &import : module->imports.imports) {
            looks.emplace("", import.header);
        }
    }

    looks.erase({"", ""});  // an import of a module's

    for (const std::string &dir : _include_dirs) {
        text += "\t" + escaped_field(dir);
    }

    for (std::string_view dir : SYSTEM_DIRS) {
        text += "\t" + std::string(dir);
    }

    for (const auto &[dir, name] : looks) {
        text += "\t" + escaped_field(dir) + "\t" + escaped_field(name);
    }

    return text;
}

/** CReader::unknown_lookup_dirs. */
std::set<std::string> HeaderReader::unknown_lookup_dirs() const {
    if (_unknown_lookups.empty()) {
        return {};
    }

    std::set<std::string> dirs(SYSTEM_DIRS.begin(), SYSTEM_DIRS.end());
    dirs.insert(_include_dirs.begin(), _include_dirs.end());

    for (const std::string &file : _unknown_lookups) {
        dirs.insert(directory_of(file));
    }

    return dirs;
}

/** CReader::found. */
std::string HeaderReader::found(const std::string &lookups) {
    std::vector<std::string> parts;

    for (const auto &part : std::views::split(lookups, '\t')) {
        parts.push_back(unescaped_field({part.begin(), part.end()}));
    }

    auto looks_at = parts.begin() + 1 + std::atoi(parts[0].c_str());
    std::set<Look> looks;

    for (auto at = looks_at; at != parts.end(); at += 2) {
        looks.emplace(at[0], at[1]);
    }

    return found_digest(looks, {parts.begin() + 1, looks_at});
}

/**
 * The digest of what each of `looks` finds: the paths that exist, in the lookup's directory and then in each of `dirs`,
 * the -I, CPATH and C_INCLUDE_PATH directories, in order, a text `--unsaved` gave counting as a file. Two runs that
 * get the same digest find each name where the other did, and as system headers when the other did, as the cache's key
 * holds the other flags and C_INCLUDE_PATH's value.
 */
std::string HeaderReader::found_digest(const std::set<Look> &looks, const std::vector<std::string> &dirs) {
    std::string text;
    auto add = [&](const std::string &dir, const std::string &name) {
        std::string path = dir + "/" + name;
        auto [exists, fresh] = _exists.try_emplace(path);
        exists->second = fresh ? source_exists(path) : exists->second;
        text += exists->second ? path + "\n" : "";
    };

    for (const auto &[dir, name] : looks) {
        if (!dir.empty()) {
            add(dir, name);
        }

        for (const std::string &include : dirs) {
            add(include, name);
        }

        text += "\n";
    }

    return text_digest(text);
}

} // namespace cove
