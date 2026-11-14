#include "support/source.h"

#include <fstream>
#include <limits>
#include <sstream>
#include <utility>

#include "support/diag.h"

namespace cove {

namespace {

/** Read the whole file at `path` into `text`; false if it cannot be opened. */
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

} // namespace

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

} // namespace cove
