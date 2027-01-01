// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <optional>
#include <string>

#include "program.h"

namespace cove {

/** What `cove fmt` does with import and export lines. */
enum class ImportOrder : uint8_t {
    Keep,
    Sort,  // --sort-imports: format the file, then sort them
    Only,  // --only-imports: sort them, and lay out nothing else
};

/** What `cove fmt` does with the files it formats (docs/build/commands.md, Formatting). */
struct FormatRequest {
    bool check = false;      // --check: write nothing, print each file that would change
    std::string print;       // --print FILE: write nothing, print FILE's formatted text
    ImportOrder imports = ImportOrder::Keep;  // --sort-imports, --only-imports
    bool libraries = false;  // --libraries: also the modules of COVE_PATH and the system directory
};

/**
 * The formatted text of `module`'s file (docs/conventions.md, Formatting), from its tokens, comments, skipped lines and
 * the marks its parse left, and its imports as `imports` says; nullopt after reporting that a safety check failed.
 */
std::optional<std::string> format_module(const Module &module, ImportOrder imports);

/**
 * Format the modules `request` selects of a program whose parse reported no error: a project's source root, or a
 * single file's entry, and with `libraries` the rest. Writes, lists or prints as `request` says, then, but for
 * `print`, names each file of `program.source_files` that no module is in.
 *
 * @returns false after reporting an error, or under `check` when a file would change.
 */
bool format_program(const Program &program, const FormatRequest &request);

} // namespace cove
