// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "sema/types.h"

namespace cove {

struct Program;

/** A name a C header declares or defines as a macro, as name resolution binds it (NamePath::c_decl). */
struct CName {
    /** The type a typedef denotes, or the type of a function, variable, enumeration constant or macro. */
    const SemType *type = nullptr;

    /** A function its header marks `[[nodiscard]]` or `__attribute__((warn_unused_result))` (spec 6.1). */
    bool must_use = false;

    /** A function its header marks `noreturn`, `_Noreturn` or `[[noreturn]]`, which no test can mock (spec 7.9). */
    bool noreturn = false;

    /** A macro, which an editor colours as one (cove check --index). */
    bool is_macro = false;

    /** Where a header declares it, for cove check --index: the file as libclang names it, line and byte column. */
    std::string file{};
    unsigned line = 0;
    unsigned col = 0;

    /** A function-like macro, whose arguments need not be expressions (spec 2.4). */
    bool function_like = false;

    /** An object-like macro whose expansion is a type, `#define u8 unsigned char`; `type` is that type (spec 2.4). */
    bool names_type = false;

    /**
     * For a name the module's own preprocessor lines bring: 1 + the index into Module::directive_lines of the `#define`
     * or `#include` that brings it, which a use must follow (spec 2.4); 0 for a name of an `import c` header.
     */
    uint32_t directive = 0;
};

/**
 * What the frontend knows of the names some `import c` headers bring (spec 2.4), read through libclang. A name has
 * unknown type when it is missing here, as one starting with `__` (C23 7.1.3) that no `import c` line lists, or when
 * its entry has it: a function-like macro, an object-like one that is not an expression, a C type it does not model.
 */
struct CDeclarations {
    /** Typedef names, which the parser reads as type names. A name these headers also define as a macro is left out. */
    std::unordered_map<std::string, CName> typedefs;

    /** Functions, variables and enumeration constants. A name these headers also define as a macro is left out. */
    std::unordered_map<std::string, CName> values;

    /**
     * Names these headers define as macros, which `m::name` reaches (spec 2.5). An object-like macro whose expansion is
     * an expression has the type of that expansion (spec 2.4); any other the unknown type.
     */
    std::unordered_map<std::string, CName> macros;

    /** True if `name` is one of these typedefs, values or macros. */
    bool has(const std::string &name) const {
        return typedefs.contains(name) || values.contains(name) || macros.contains(name);
    }

    /** True if `name` is a type name here: a typedef, or a macro naming a type; a macro hides a typedef. */
    bool names_type(const std::string &name) const {
        auto macro = macros.find(name);

        return macro != macros.end() ? macro->second.names_type : typedefs.contains(name);
    }
};

struct Module;

/**
 * The module's own preprocessor lines as C, one chunk per line (spec 2.4): a `#line` naming its place, then its text,
 * or an empty line for an `#include` of a `.cove` file, which the parser reports.
 */
std::vector<std::string> directive_chunks(const Module &module);

/**
 * The module's own preprocessor lines as C, for libclang: directive_chunks joined. `starts`, when not null, gets the
 * line of the output where each preprocessor line's text starts, counted from `first_line`.
 */
std::string directives_source(const Module &module, unsigned first_line, std::vector<unsigned> *starts);

/**
 * Read each module's C file through libclang, its `import c` headers and those of the modules it imports, then its own
 * preprocessor lines, into `Module::c_exported`, `Module::c_visible` and `Module::skipped` (spec 2.2, 2.4, 2.5),
 * `program.c_macros`, `c_names`, `c_type_names` and `c_headers_digest`, and the tags of `program.types`. A module's
 * `c_exported` also holds what the modules it re-exports pass on. What was read is kept in `cove-c-headers.cache` in
 * `c_dir`, which the next run reads instead of the headers when nothing it depends on changed. A program with no
 * `import c` and no preprocessor line never calls libclang. With `program.strict_c_visibility`, a source-root module's
 * headers make visible only their own declarations and those of their private files (spec 2.4).
 *
 * @param cflags - the C compiler's flags, so libclang sees the same include directories and macros; flags starting with
 * `-g`, which change only the debug information, are left out, also of the cache key.
 * @param c_dir - the directory of `cove_types.h`, where a quoted header is searched first, as the C compiler does.
 * @returns false after reporting the libclang errors of the first file that has any, or that the cache cannot be
 * written.
 */
bool read_c_headers(Program &program, const std::vector<std::string> &cflags, const std::string &c_dir);

} // namespace cove
