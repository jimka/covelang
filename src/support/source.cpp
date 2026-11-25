// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "support/source.h"

#include <algorithm>
#include <fstream>
#include <functional>
#include <limits>
#include <sstream>
#include <utility>

#include "support/diag.h"

namespace cove {

bool read_file(const std::string &path, std::string &text) {
    std::ifstream in(path, std::ios::binary);

    if (!in) {
        return false;
    }

    std::ostringstream buffer;
    buffer << in.rdbuf();
    text = std::move(buffer).str();

    return true;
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
    auto file = std::make_unique<SourceFile>();
    file->path = path;

    if (!read_file(path, file->text)) {
        return nullptr;
    }

    // Offsets are stored as uint32_t to keep tokens and locations small; a source file of 4 GiB or more is not a
    // realistic input, so it is rejected rather than supported with wider offsets.
    if (file->text.size() >= std::numeric_limits<uint32_t>::max()) {
        return nullptr;
    }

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

    if (read_file(path, existing) && existing == text) {
        return true;
    }

    std::ofstream out(path, std::ios::binary);
    out << text;

    if (!out) {
        error_general("cannot write '" + path + "'");

        return false;
    }

    return true;
}

std::string files_digest(const std::vector<std::string> &paths) {
    std::string inputs;

    for (const std::string &path : paths) {
        std::string text;

        if (!read_file(path, text)) {
            return "";
        }

        // The length before each file's text marks where it ends, so two different lists never give the same string.
        inputs += path + "\n" + std::to_string(text.size()) + "\n" + text;
    }

    return text_digest(inputs);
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

} // namespace cove
