// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <string>
#include <vector>

#include "program.h"

// Unused imports (docs/build/projects.md, warn_unused_imports): the module imports of the source root's files that
// nothing in the file uses, found once after an error-free check for the warning and for the editor index alike.

namespace cove {

/** An unused import, or an unused entry of a used import (docs/build/projects.md, warn_unused_imports). */
struct UnusedImport {
    const Module *module = nullptr;
    const Import *import = nullptr;

    /** "" for the whole import, "*" for its `{ * }`, else the listed name as written before `as`. */
    std::string entry;

    /** Where to warn: Import::loc, the entry's ImportedName::loc, or Import::wildcard_loc. */
    Loc loc;
};

/**
 * The unused imports of every module of the source root, test files included, in the order of the modules and of
 * their imports, an import's entries in list order. Every module import is judged, an export line naming it being a
 * use; C headers never are. Call only after a check that reported no error.
 */
std::vector<UnusedImport> find_unused_imports(Program &program);

/** The message for a finding, without the `(warn_unused_imports)` suffix. */
std::string unused_import_message(const UnusedImport &unused);

} // namespace cove
