// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "support/source.h"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <functional>
#include <limits>
#include <sstream>
#include <sys/stat.h>
#include <unistd.h>
#include <unordered_map>
#include <utility>

#include "support/diag.h"

namespace cove {

namespace {

/**
 * The largest text read_unsaved takes, 64 MiB: thousands of times std's largest file, so no editor buffer of Cove
 * source comes near it, while a count past it, as a negative one read as unsigned, is rejected before memory is set
 * aside for it, and one below it costs no more than 64 MiB before a short stdin ends the read.
 */
constexpr size_t MAX_UNSAVED_BYTES = size_t{64} << 20;

/** The texts read_unsaved read, by canonical path, which load_source gives instead of the saved files. */
std::unordered_map<std::string, std::string> g_unsaved;

/** The digest of each file's text as this run read or wrote it, by digest_key; "" for one it cannot read. */
std::unordered_map<std::string, std::string> g_digests;

/** `path` without a leading `./`, which libclang's names keep and clang's dependency files leave out. */
std::string digest_key(std::string path) {
    while (path.starts_with("./")) {
        path.erase(0, std::min(path.find_first_not_of('/', 1), path.size()));
    }

    return path;
}

/**
 * `path` made absolute, with its symbolic links resolved as far as it exists, so that two names of a file agree;
 * absolute comes first, as weakly_canonical leaves a relative path relative when nothing of it exists.
 */
std::string canonical_path(const std::string &path) {
    std::error_code ec;

    return std::filesystem::weakly_canonical(std::filesystem::absolute(path, ec), ec).string();
}

/**
 * Whether the file at `path` is too large for the 32-bit offsets of tokens and locations: 4 GiB or more. Offsets are
 * stored as uint32_t to keep tokens and locations small; a source file of 4 GiB or more is not a realistic input, so
 * it is rejected rather than supported with wider offsets.
 */
bool too_large(const std::string &path) {
    std::error_code ec;
    uintmax_t size = std::filesystem::file_size(path, ec);

    return !ec && size >= std::numeric_limits<uint32_t>::max();
}

/** Write `text` in place of what `path` holds, if anything; false with errno set when not all of it is written. */
bool write_whole(const std::string &path, const std::string &text) {
    std::ofstream out(path, std::ios::binary);
    out << text;
    out.close();  // the last of `text` is written here, so only now is it known whether all of it was

    return !out.fail();
}

/** Note that `path` now holds `text`, or report `why` it cannot be written; whether `why` is empty. */
bool end_write(const std::string &path, const std::string &text, const std::string &why) {
    if (why.empty()) {
        g_digests[digest_key(path)] = text_digest(text);
    } else {
        error_general("cannot write '" + path + "': " + why);
    }

    return why.empty();
}

} // namespace

Spot Loc::spot() const {
    if (file == nullptr) {
        return {};
    }

    auto next_line = std::ranges::upper_bound(file->line_starts, offset);

    return {static_cast<uint32_t>(next_line - file->line_starts.begin()), offset - *std::prev(next_line) + 1};
}

bool on_later_line(const Loc &loc, const Loc &before) {
    return std::string_view(loc.file->text).substr(before.offset, loc.offset - before.offset).find('\n') !=
           std::string_view::npos;
}

TextRange doc_comment(std::span<const Comment> comments, uint32_t first, uint32_t signature) {
    for (const Comment &c : comments) {
        if (c.range.line == signature && c.range.end_line == signature && c.alone_after && !c.alone_before) {
            return c.range;
        }
    }

    auto alone = [](const Comment &c) { return c.alone_before && c.alone_after; };
    auto above = std::ranges::find_if(comments, [&](const Comment &c) { return c.range.end_line + 1 == first; });

    if (above == comments.end() || !alone(*above)) {
        return {};
    }

    TextRange doc = above->range;

    for (auto run = above; above->line_comment && run != comments.begin();) {
        --run;

        if (!run->line_comment || !alone(*run) || run->range.end_line + 1 != doc.line) {
            break;
        }

        doc.line = run->range.line;
        doc.col = run->range.col;
    }

    return doc;
}

TextRange module_doc_comment(std::span<const Comment> comments, uint32_t first, bool declaration,
                             const SourceFile &file) {
    for (const Comment &c : comments) {
        std::string_view text = file.line_text(c.range.line).substr(c.range.col - 1);
        bool doc = text.starts_with("/**") && !text.starts_with("/**/");
        bool above_declaration = declaration && c.range.end_line + 1 == first;

        if (doc && c.alone_before && c.alone_after && c.range.end_line < first && !above_declaration) {
            return c.range;
        }
    }

    return {};
}

std::string unreadable_source(const std::string &path, const std::string &name) {
    return too_large(path) ? "'" + name + "' is 4 GiB or larger, past the largest source file Cove reads"
                           : "cannot read '" + name + "'";
}

bool read_file(const std::string &path, std::string &text) {
    std::ifstream in(path, std::ios::binary);

    if (!in) {
        return false;
    }

    std::ostringstream buffer;
    buffer << in.rdbuf();
    text = buffer.view();  // a copy, as the buffer has up to as much room again as it holds

    return true;
}

bool read_unsaved(std::istream &in) {
    bool ok = true;
    size_t size = 0;

    while (ok && in >> size) {
        std::string path;
        in.get();  // the space before the path
        std::getline(in, path);
        std::string text(std::min(size, MAX_UNSAVED_BYTES), '\0');
        ok = !path.empty() && size <= MAX_UNSAVED_BYTES && in.read(text.data(), static_cast<std::streamsize>(size));

        if (ok) {
            g_unsaved[canonical_path(path)] = std::move(text);
        }
    }

    // A short text, a count past MAX_UNSAVED_BYTES, or something other than a count where a header should start.
    if (!ok || !in.eof()) {
        error_general("'--unsaved' needs '<bytes> <path>' lines on stdin, each followed by that many bytes");

        return false;
    }

    return true;
}

std::vector<std::string> unsaved_paths() {
    std::vector<std::string> paths;

    for (const auto &[path, text] : g_unsaved) {
        paths.push_back(path);
    }

    std::ranges::sort(paths);

    return paths;
}

const std::string *unsaved_text(const std::string &path) {
    // The map is empty unless `cove check --unsaved` filled it, and then no path needs to be made canonical.
    auto unsaved = g_unsaved.empty() ? g_unsaved.end() : g_unsaved.find(canonical_path(path));

    return unsaved != g_unsaved.end() ? &unsaved->second : nullptr;
}

bool source_exists(const std::string &path) {
    std::error_code ec;

    return std::filesystem::is_regular_file(path, ec) || unsaved_text(path) != nullptr;
}

std::string_view trimmed(std::string_view text) {
    size_t first = text.find_first_not_of(" \t");

    return first == std::string_view::npos ? "" : text.substr(first, text.find_last_not_of(" \t") - first + 1);
}

std::string_view SourceFile::line_text(uint32_t line) const {
    if (line == 0 || line > line_starts.size()) {
        return {};
    }

    size_t begin = line_starts[line - 1];
    size_t end = text.find('\n', begin);

    if (end == std::string::npos) {
        end = text.size();
    }

    return std::string_view(text).substr(begin, end - begin);
}

std::unique_ptr<SourceFile> load_source(const std::string &path) {
    std::string text;

    if (const std::string *unsaved = unsaved_text(path)) {
        text = *unsaved;
    } else if (too_large(path) || !read_file(path, text)) {
        return nullptr;
    }

    return make_source(path, std::move(text));
}

std::unique_ptr<SourceFile> make_source(const std::string &path, std::string text) {
    auto file = std::make_unique<SourceFile>();
    file->path = path;
    file->text = std::move(text);
    file->line_starts.push_back(0);

    for (size_t i = 0; i < file->text.size(); i++) {
        if (file->text[i] == '\n') {
            file->line_starts.push_back(static_cast<uint32_t>(i + 1));
        }
    }

    return file;
}

bool write_file(const std::string &path, const std::string &text) {
    // An unchanged file is left alone, so it keeps its timestamp and the tools that compare times see no edit.
    std::string existing;
    bool written = (read_file(path, existing) && existing == text) || write_whole(path, text);

    return end_write(path, text, written ? "" : std::strerror(errno));
}

bool replace_file(const std::string &path, const std::string &text) {
    std::string temporary = path + "." + std::to_string(getpid()) + std::string(TEMP_SUFFIX);
    struct stat old{};
    struct stat made{};
    bool existed = stat(path.c_str(), &old) == 0;

    if (existed) {
        // Made before it holds any text, so that nobody reads the text of a private file meanwhile.
        close(open(temporary.c_str(), O_WRONLY | O_CREAT | O_CLOEXEC, S_IRUSR | S_IWUSR));
    }

    bool replaced = write_whole(temporary, text);

    if (replaced && existed && stat(temporary.c_str(), &made) == 0) {
        // Only root may give a file to its owner, as in a container, and others only to a group of theirs.
        if (made.st_uid != old.st_uid || made.st_gid != old.st_gid) {
            (void)!chown(temporary.c_str(), static_cast<uid_t>(-1), old.st_gid);
            (void)!chown(temporary.c_str(), old.st_uid, static_cast<gid_t>(-1));
        }

        replaced = made.st_mode == old.st_mode || chmod(temporary.c_str(), old.st_mode) == 0;
    }

    replaced = replaced && rename(temporary.c_str(), path.c_str()) == 0;
    int failed = errno;

    if (!replaced) {
        unlink(temporary.c_str());
        errno = failed;
    }

    return replaced;
}

bool write_source(const std::string &path, const std::string &text) {
    std::error_code missing;
    std::filesystem::path file = std::filesystem::canonical(path, missing);  // what a symbolic link leads to
    file = missing ? std::filesystem::path(path) : file;
    std::error_code unknown;
    std::string why;

    if (std::filesystem::is_symlink(file, unknown)) {
        why = missing.message();  // the link leads to no file
    } else if (!missing && access(file.c_str(), W_OK) != 0) {
        why = std::strerror(errno);
    } else if (access((file.parent_path() / ".").c_str(), W_OK) != 0) {
        why = "its directory takes no new file: " + std::string(std::strerror(errno));
    } else if (!replace_file(file, text)) {
        why = std::strerror(errno);
    }

    return end_write(path, text, why);
}

std::string cache_home() {
    for (const auto &[variable, dir] : {std::pair{"XDG_CACHE_HOME", ""}, {"HOME", ".cache"}}) {
        const char *base = std::getenv(variable);

        if (base != nullptr && std::filesystem::path(base).is_absolute()) {
            return (std::filesystem::path(base) / dir).lexically_normal().string();
        }
    }

    return "";
}

std::string files_digest(const std::vector<std::string> &paths) {
    std::string inputs;

    for (const std::string &path : paths) {
        const std::string &digest = file_digest(path);

        if (digest.empty()) {
            return "";
        }

        inputs += path + "\n" + digest + "\n";
    }

    return text_digest(inputs);
}

const std::string &file_digest(const std::string &path) {
    auto [found, fresh] = g_digests.try_emplace(digest_key(path));

    if (fresh) {
        const std::string *unsaved = unsaved_text(path);
        std::string text;
        found->second = unsaved != nullptr ? text_digest(*unsaved) : read_file(path, text) ? text_digest(text) : "";
    }

    return found->second;
}

bool note_read(const std::string &path, std::string_view text) {
    std::string digest = text_digest(text);

    return g_digests.try_emplace(digest_key(path), digest).first->second == digest;
}

std::string text_digest(std::string_view text) {
    return std::to_string(std::hash<std::string_view>{}(text));
}

std::vector<std::string> dropped_lines(const std::string &record, const std::vector<std::string> &current) {
    std::string text;
    read_file(record, text);
    std::istringstream lines(text);
    std::vector<std::string> dropped;

    for (std::string line; std::getline(lines, line);) {
        if (!line.empty() && std::ranges::find(current, line) == current.end()) {
            dropped.push_back(line);
        }
    }

    return dropped;
}

std::vector<std::string_view> c_tokens(std::string_view text) {
    auto word_char = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_'; };
    auto digit = [&](size_t i) { return i < text.size() && std::isdigit(static_cast<unsigned char>(text[i])) != 0; };
    // A number runs on through `.` and a digit separator, as C's pp-number does (C23 6.4.8); an exponent's sign starts
    // another number.
    auto in_number = [&](size_t i) {
        return word_char(text[i]) || text[i] == '.' ||
               (text[i] == '\'' && i + 1 < text.size() && word_char(text[i + 1]));
    };
    std::vector<std::string_view> tokens;

    for (size_t start = 0, i = 0; i < text.size(); start = i) {
        bool number = digit(i) || (text[i] == '.' && digit(i + 1));

        while (i < text.size() && (number ? in_number(i) : word_char(text[i]))) {
            i++;
        }

        if (i < text.size() && (text[i] == '"' || text[i] == '\'')) {  // a literal, with its prefix
            for (char close = text[i++]; i < text.size() && text[i++] != close;) {
                i += text[i - 1] == '\\' ? 1 : 0;
            }
        }

        i += i == start ? 1 : 0;

        if (std::isspace(static_cast<unsigned char>(text[start])) == 0) {
            tokens.push_back(text.substr(start, i - start));
        }
    }

    return tokens;
}

std::vector<std::string_view> c_identifiers(std::string_view text) {
    std::vector<std::string_view> names = c_tokens(text);
    std::erase_if(names, [](std::string_view token) {
        return (std::isalpha(static_cast<unsigned char>(token[0])) == 0 && token[0] != '_') ||
               token.find_first_of("\"'") != std::string_view::npos;
    });

    return names;
}

} // namespace cove
