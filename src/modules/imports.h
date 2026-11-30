// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "support/source.h"

namespace cove {

struct Module;

/**
 * A name listed in a selective import, `import io { print, Writer as W };` (spec 2.5), or after a C header,
 * `import c "h" { __foo };` (spec 2.4).
 */
struct ImportedName {
    std::string name;
    Loc loc;

    /** The name it is bound as in the importing file: `name`, or the `as` alias, which a C header's list lacks. */
    std::string binding;
    Loc binding_loc;
};

enum class ImportKind : uint8_t {
    Module,
    CHeader,
};

/** One `import` statement (spec 2). */
struct Import {
    ImportKind kind = ImportKind::Module;

    /**
     * `export import a::b;`: importers of this file's module reach a::b through it (spec 2.2). An error for a C
     * header.
     */
    bool is_export = false;

    Loc loc;

    /** Module path segments, `net::http` -> {"net", "http"}. Empty for C headers. */
    std::vector<std::string> path;

    /** The place of each `path` segment, for cove check --index. */
    std::vector<Loc> path_locs;

    /** The name this import binds in the importing file: the last path segment, or the `as` alias (spec 2.5). */
    std::string binding;
    Loc binding_loc;

    /**
     * Names made usable unqualified by a selective import; on `export import`, also the only names it passes on (spec
     * 2.2). For `import c "h" { … };`, the names starting with `__` it makes visible (spec 2.4).
     */
    std::vector<ImportedName> names;

    /** `import a::b { * };`: every name `b::name` names a Cove declaration by is usable unqualified (spec 2.5). */
    bool is_wildcard = false;

    /** The place of the `*` of `{ * }`, set with is_wildcard; where an unused `*` is reported (warn_unused_imports). */
    Loc wildcard_loc;

    /** For `import c "h";`, the header name without quotes. */
    std::string header;

    /** For `import c "h" link "a", "b";`, the libraries to link, {"a", "b"} (spec 2.4). Empty otherwise. */
    std::vector<std::string> libs;

    /** For `import c "h" … pkg "p", "q";`, the pkg-config packages the program needs, {"p", "q"} (spec 2.4). */
    std::vector<std::string> packages;

    /** The imported module, set by the import pre-pass; null for a C header and for an import that failed. */
    Module *target = nullptr;

    /** The module path joined with `::`. */
    std::string module_name() const;

    /** True if this is an `export import` that passes `name` on: any name without a list, else a listed one (spec 2.2). */
    bool passes_on(const std::string &name) const;
};

/** The parsed import section of one file. */
struct ImportSection {
    std::vector<Import> imports;

    /** Byte offset of the first token after the import section; the parser starts there. */
    uint32_t body_offset = 0;
};

/**
 * Read a file's import section without lexing the rest of the file (spec 2.1).
 *
 * The section ends at the first token that is not part of an `import` statement. A later `import` is diagnosed by
 * the parser, which sees it as an ordinary token.
 *
 * @param file - file to scan.
 * @param out - receives the imports and the offset where declarations begin.
 * @returns false if the section is malformed; the error is already reported.
 */
bool scan_import_section(const SourceFile &file, ImportSection &out);

/** Join module path segments with `separator`. */
std::string join_path(const std::vector<std::string> &segments, const std::string &separator);

} // namespace cove
