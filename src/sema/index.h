// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <functional>
#include <ostream>
#include <string_view>
#include <vector>

#include "program.h"
#include "sema/unused_imports.h"

namespace cove {

/** The first line of an index: its kind and the number of the format, which readers of another refuse. */
inline constexpr std::string_view INDEX_START = "index\t4";

/** A line of an index as each_index_line gives it. */
struct IndexLine {
    std::vector<std::string_view> fields;  // its kind first
    std::vector<std::string_view> files;   // by number: "", its section's own, then those of the `path` lines

    /** Field `i`; empty for one the line leaves out. */
    std::string_view operator[](size_t i) const { return i < fields.size() ? fields[i] : ""; }

    /** The path of the file whose number field `i` holds; empty for none. */
    std::string_view file(size_t i) const;
};

/**
 * Give `take` each line of `text`, an index or the names of write_names (docs/build/editor-index.md, The editor index),
 * but the lines that say the format, a section and its files.
 */
void each_index_line(std::string_view text, const std::function<void(const IndexLine &)> &take);

/**
 * Write the editor index of `cove check --index` (docs/build/editor-index.md, The editor index): a section per file the
 * program's modules are in and per C header read for them, with the facts about that file, and one of what is about no
 * file. The text of a section is the same as long as its facts and its file's text are. With Program::index_entry_only,
 * only the section of the entry is written. The program is not const because an instance's fields are built and types
 * are made on first use.
 *
 * @param cflags - the C compiler's flags, for the number types' limits.
 * @param unused - the unused imports, an `unused` line each; null when the check had errors, so that no import was
 * judged, which a `paused` line with the error count says.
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
 * Write what each of `modules` declares for its importers, for ModuleNames: sections as write_index's, with `module`,
 * `place` and `export` lines, and an `extends` line per impl function (function_keys). A name that `m::name`
 * reaches (spec 2.5) is exported only if the module or an `import c` header of its own declares it, or if the module
 * declares nothing and only passes names on, but for a C name whose header one of its submodules imports. A static, and
 * a Cove name that starts with `_`, has no line. Needs collected declarations only.
 */
void write_names(Program &program, const std::vector<const Module *> &modules, std::ostream &out);

} // namespace cove
