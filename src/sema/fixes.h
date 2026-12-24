// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <optional>
#include <string>
#include <vector>

#include "program.h"
#include "support/diag.h"

// The fixes of diagnostics (docs/build/editor-index.md, Fixes): exact edits, each of which removes the diagnostic it is
// given to, printed by `cove check --index` for the editor. Every fix goes through offer.

namespace cove {

/** Give the last error or warning a fix (fix), only in a module of the source root, whose files are the user's. */
void offer(const Module &module, const std::string &title, const std::vector<Edit> &edits);

/**
 * The name `module` calls the module `target` by: its import's binding, else that of the import this adds to `edits`,
 * once; none when `target` is `module` itself or another import has taken the name.
 */
std::optional<std::string> reach_module(const Module &module, const std::string &target, std::vector<Edit> &edits);

/** Offer the import of the module `target`, unless `module` has it already or cannot have it (reach_module). */
void offer_import(const Module &module, const std::string &target);

/**
 * For `path`, whose first segment names no module: offer each module whose own path ends with the most segments of
 * `path`, its last left out, that any module's does, imported and `path` written by its name.
 */
void offer_matching_modules(const Program &program, const Module &module, const NamePath &path);

/** Offer to list `name`, which is not declared, in `import`, whose module exports it, and to qualify it by its name. */
void offer_declared_name(const Module &module, const Import &import, const Ident &name);

/**
 * Report `message` at `loc`, and when `name`, which it says is missing, is defined in an impl in `impl_module`, which
 * `module` does not import, say so and offer the import (spec 3.5); `impl_module` is null for none.
 */
void error_out_of_scope(const Module &module, const Loc &loc, const std::string &message, const std::string &name,
                        const Module *impl_module);

/** Offer the functions `missing` from the trait impl `impl`, with bodies that trap, if its file can declare them. */
void offer_missing_functions(const Program &program, const ImplInfo &impl, const std::vector<const Decl *> &missing);

} // namespace cove
