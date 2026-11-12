#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace cove {

/**
 * A source file loaded into memory.
 *
 * Tokens and AST nodes hold views into `text`, so a SourceFile must outlive everything parsed from it.
 */
struct SourceFile {
    std::string path;
    std::string text;
    std::vector<uint32_t> line_starts;

    /**
     * Return the text of one line, without its line terminator.
     *
     * @param line - 1-based line number.
     */
    std::string_view line_text(uint32_t line) const;
};

/** A position in a source file. Line and column are 1-based; a default Loc has no file. */
struct Loc {
    const SourceFile *file = nullptr;
    uint32_t offset = 0;
    uint32_t line = 0;
    uint32_t col = 0;
};

/**
 * Read a file into memory.
 *
 * @param path - path to read; also used as the file's name in diagnostics and #line directives.
 * @returns the loaded file, or nullptr if it cannot be read.
 */
std::unique_ptr<SourceFile> load_source(const std::string &path);

/**
 * Write `text` to a file, replacing its contents. A file that already holds `text` is left untouched.
 *
 * @returns false after reporting "cannot write '<path>'" if the file cannot be written.
 */
bool write_file(const std::string &path, const std::string &text);

} // namespace cove
