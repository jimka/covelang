// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <functional>
#include <optional>
#include <ostream>
#include <string>
#include <string_view>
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
 * once, which binds the path's last two segments joined by `_`, `std_io`, if another import has taken the last; none
 * when `target` is `module` itself or that name is taken too.
 */
std::optional<std::string> reach_module(const Module &module, const std::string &target, std::vector<Edit> &edits);

/** The insertion of `name` into the list of `import`, a statement of `module`'s file, or of a list with it. */
Edit list_edit(const Module &module, const Import &import, const std::string &name);

/** How a file writes a name of a module: `qualifier`, then the name, once `edits`, at most one insertion, is made. */
struct NameReach {
    std::string qualifier;
    std::vector<Edit> edits;
};

/**
 * How `module` comes to write `name` of the module `target`, which it does not see: listed by an import this adds, with
 * reach_module's name for the module, or in its import's list; after the binding of its import without a list. None
 * when `target` is `module` itself or its import lists `*`, which bring the name already, or no name is free.
 */
std::optional<NameReach> reach_name(const Module &module, const std::string &target, const std::string &name);

/**
 * After a diagnostic that `name` names nothing this file can use: a note for each import whose module declares it as
 * something that fits `use`, with its fixes (spec 2.5); true if there is one.
 */
bool note_imported_declaration(const Module &module, const Ident &name, NameUse use);

/** Whether `written`, of 3 letters or more, is `meant` with a letter, no digit, added, missing or replaced, or 2 swapped. */
bool is_misspelling(std::string_view written, std::string_view meant);

/**
 * After an error that `name` names nothing: a note asking whether a name it may be a misspelling of was meant, or one
 * of two or three, each with the fix that writes it; nothing for more. The names tried are `more`, those `module`'s
 * imports bind, the C names it sees, and every name in the text of the modules it reaches, so all they declare.
 * @param fits - whether a name would be right in `name`'s place: the lookup that did not find `name`.
 */
void suggest_spelling(const Module &module, const Ident &name, const std::vector<std::string> &more,
                      const std::function<bool(const std::string &)> &fits);

/**
 * After an error that `name`, used as `use`, is not declared in `module`: a note for each import whose module declares
 * it, and one for all the modules an import could name that do, each with its fix; or, if there is none, a note that a
 * module Cove cannot read may declare it (ModuleNames).
 */
void note_declaring_modules(const Program &program, const Module &module, const Ident &name, NameUse use);

/**
 * Report that the first segment of `path` names no module `module` binds, offering the modules it could mean and the
 * import of a type or trait of that name.
 */
void error_unknown_module(const Program &program, const Module &module, const NamePath &path);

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
 * Report `message` at `loc`, and when `name`, which it says is missing, is defined in an impl in each of `impl_modules`,
 * which `module` does not import, say so and offer each import (spec 3.5).
 */
void error_out_of_scope(const Module &module, const Loc &loc, const std::string &message, const std::string &name,
                        const std::vector<std::string> &impl_modules);

/** A type and the kind of its impls' functions that a lookup searched for a name. */
using SearchedOwner = std::pair<const SemType *, ImplFunctionKind>;

/**
 * The modules to import for the function `name`, which a lookup in `module` did not find in scope in `owners`: that of
 * the first one that the program loads, else each whose impls define it, by the list of names (function_keys).
 */
std::vector<std::string> missing_impl_modules(const Program &program, const Module &module,
                                              const std::vector<SearchedOwner> &owners, const std::string &name);

/** `type`, its own qualifiers aside, as `module`'s file writes it without a further import; none if it cannot. */
std::optional<std::string> source_type(const Program &program, const Module &module, const SemType *type);

/** Offer the functions `missing` from the trait impl `impl`, with bodies that trap, if its file can declare them. */
void offer_missing_functions(const Program &program, const ImplInfo &impl, const std::vector<const Decl *> &missing);

/** Offer a function `callee`, the name of nothing, before the declaration that calls it, if its types can be told. */
void offer_function(const Program &program, const Module &module, const Ident &callee, const SemType *owner);

/** Offer an impl of `trait` with `trait_args` for `type`, which has none, above the declaration at `loc`. */
void offer_impl(const Program &program, const Module &module, const Loc &loc, const SemType *type, const Symbol &trait,
                const std::vector<const SemType *> &trait_args);

/**
 * Warn at each function of the source root's modules without a doc comment, with the fix that adds one without its
 * texts (docs/build/projects.md, warn_missing_docs): methods and traits' functions too, but not `main`, a test or
 * benchmark, nor a trait impl's function, which has the trait's.
 */
void warn_missing_docs(const Program &program);

/**
 * Write `module`'s `rewrite` lines, those of its section (docs/build/editor-index.md): edits an editor offers where no
 * error stands.
 */
void write_rewrites(const Program &program, const Module &module, std::ostream &out);

} // namespace cove
