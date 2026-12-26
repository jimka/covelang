// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <ostream>

#include "program.h"
#include "sema/unused_imports.h"

namespace cove {

/**
 * Write the editor index of `cove check --index` (docs/build/editor-index.md, The editor index): one tab-separated line
 * per name in each module's file, in the order of the modules and of the names in each file, with how a use uses it,
 * then the file's blocks and the receiver of each `.`; then, sorted, the lines of each declaration's lines and its
 * type's declaration, of each impl, of what `m::name` reaches through each module and of the module names, names and
 * tags each file sees (spec 2.5), and of each import statement, argument and parameter list, doc comment, C declaration
 * and module name; then the members of each receiver; then a line per pair of modules where the first can call the
 * second's impls (spec 3.5); then a line per module an import could name (importable_modules), then the
 * size and limits of each number type (number_limits); last a line per keyword.
 * With Program::index_entry_only, only the lines a file has of its own are written, those of the entry's names, blocks,
 * receivers, arguments and words.
 * The program is not const because an instance's fields are built and types are made on first use.
 *
 * @param cflags - the C compiler's flags, for the number types' limits.
 * @param unused - the unused imports, an `unused` line each among the sorted lines; null when the check had errors, so
 * that no import was judged, which one `unused` line with the error count says before the keyword lines.
 */
void write_index(Program &program, const std::vector<std::string> &cflags, std::ostream &out,
                 const std::vector<UnusedImport> *unused);

/** The index kind of a module-level symbol or impl function, one of VS Code's semantic token types. */
const char *symbol_kind(const Symbol &sym);

/** The index kind of a C name: `type` where a type is named, else `macro`, `function` or `variable`. */
const char *c_kind(const CName &c, bool as_type);

/** The macro, function-like or not, whose name `e` calls; null where `e` calls no macro. */
const CName *called_macro(const Expr &e);

/** What evaluating an expression may do beyond giving its value, from the weakest: Untold where Cove cannot tell. */
enum class Effect : uint8_t { None, Untold, Acts };

/**
 * The Effect of `e` itself, without that of its operands and of the operand it writes (written_operand): it acts as a
 * call, an operator's of a trait too, or as a read of a volatile object, not `addressed`; a macro's name or a call of a
 * function-like one does what libclang reads in its expansion (has_effects), where it is used first
 * (MacroAnswer::effects, CName::effects), untold for one that is no expression or a call C reports an error for.
 */
Effect own_effect(const Expr &e, bool addressed);

/** The macro `c` holds, else its typedef, else its value, with its index kind; nothing if it holds none. */
std::optional<std::pair<const char *, const CName *>> c_declared(const CMeaning &c);

/**
 * Write what each of `modules` declares for its importers, for ModuleNames: sorted `module`, `export`, `cdecl`, `doc`
 * and `span` lines, as write_index's, but an `export` line for a name that `m::name` reaches (spec 2.5) only if the
 * module, or an `import c` header of its own, declares it, or if the module declares nothing and only passes names on,
 * but for a C name whose header one of its submodules imports; none for a static or a Cove name that starts with `_`.
 * Needs collected declarations only.
 */
void write_names(Program &program, const std::vector<const Module *> &modules, std::ostream &out);

} // namespace cove
