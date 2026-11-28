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
};

/**
 * Read the `import c` headers through libclang into `Module::c_exported` and `Module::c_visible` (spec 2.2, 2.5),
 * `program.c_macros` and the tags of `program.types`. A module's `c_exported` also holds what the modules it
 * re-exports pass on. What was read is kept in `cove-c-headers.cache` in `c_dir`, which the next run reads instead of
 * the headers when nothing it depends on changed. A program that imports no header never calls libclang. With
 * `program.strict_c_visibility`, a source-root module's headers make visible only their own declarations and those of
 * their private files (spec 2.4).
 *
 * @param cflags - the C compiler's flags, so libclang sees the same include directories and macros; flags starting with
 * `-g`, which change only the debug information, are left out, also of the cache key.
 * @param c_dir - the directory of `cove_types.h`, where a quoted header is searched first, as the C compiler does.
 * @returns false after reporting the libclang errors of the first file that has any, or that the cache cannot be
 * written.
 */
bool read_c_headers(Program &program, const std::vector<std::string> &cflags, const std::string &c_dir);

} // namespace cove
