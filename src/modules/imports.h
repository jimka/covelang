// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "lex/lexer.h"
#include "support/source.h"

namespace cove {

struct Module;

/** Bytes `begin` to `end` of a file. */
struct ByteSpan {
    uint32_t begin = 0;
    uint32_t end = 0;
};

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

    /** `n` or `n as m`. */
    std::string text() const { return binding == name ? name : name + " as " + binding; }

    /** The bytes of that in the file. */
    ByteSpan span() const { return {loc.offset, binding_loc.offset + static_cast<uint32_t>(binding.size())}; }
};

enum class ImportKind : uint8_t {
    Module,
    CHeader,
};

/** One `import` statement (spec 2). */
struct Import {
    ImportKind kind = ImportKind::Module;

    /** `export a::b;` or `export c "h";` names this line: it passes on everything it brings (spec 2.2). */
    bool passes_whole = false;

    /** The names export lists pass on through this line, `n` of `export { n }` or `export { m::n }` (spec 2.2). */
    std::vector<std::string> passed_names;

    Loc loc;

    /** Module path segments, `net::http` -> {"net", "http"}. Empty for C headers. */
    std::vector<std::string> path;

    /** The place of each `path` segment, for cove check --index. */
    std::vector<Loc> path_locs;

    /** The name this import binds in the importing file: the last path segment, or the `as` alias (spec 2.5). */
    std::string binding;
    Loc binding_loc;

    /**
     * Names made usable unqualified by a selective import (spec 2.5). For `import c "h" { … };`, the names starting
     * with `__` it makes visible (spec 2.4).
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

    /** For `import c "h" … pkg "p", "q >= 1.2";`, the pkg-config requirements, as written (spec 2.4). */
    std::vector<std::string> packages;

    /** Its list's `{` and `}`, no file without a list, and its `;`, for cove check --index. */
    Loc list_open;
    Loc list_close;
    Loc end;

    /** The imported module, set by the import pre-pass; null for a C header and for an import that failed. */
    Module *target = nullptr;

    /** The module path joined with `::`. */
    std::string module_name() const;

    /** True if an export line names this line, whole or for a name (spec 2.2). */
    bool passes_any() const;

    /** True if this line passes `name` on: whole, or `name` is one of passed_names (spec 2.2). */
    bool passes_on(std::string_view name) const;
};

/** An entry of an export list, `n` or `m::n` (spec 2.2). */
struct ExportedName {
    /** `m` of `m::n`; empty for a bare name. */
    std::string qualifier;
    Loc qualifier_loc;

    std::string name;
    Loc loc;

    /** The import line it passes `name` on from, set by attach_exports; null for a C name of the file's own headers. */
    const Import *import = nullptr;

    /** `n` or `m::n`. */
    std::string text() const { return (qualifier.empty() ? "" : qualifier + "::") + name; }

    /** The bytes of that in the file. */
    ByteSpan span() const {
        return {(qualifier.empty() ? loc : qualifier_loc).offset, loc.offset + static_cast<uint32_t>(name.size())};
    }
};

enum class ExportKind : uint8_t {
    Module,   // export a::b;
    CHeader,  // export c "h";
    List,     // export { n, m::k };
};

/** One export line (spec 2.2). */
struct Export {
    ExportKind kind = ExportKind::Module;

    /** Its `export`. */
    Loc loc;

    /** For `export a::b;`, the module path's segments and the place of each. */
    std::vector<std::string> path;
    std::vector<Loc> path_locs;

    /** For `export c "h";`, the header name without quotes. */
    std::string header;

    /** For `export { … };`, its entries. */
    std::vector<ExportedName> names;

    /** Its `;`. */
    Loc end;

    /** The import line it names, set by attach_exports (Module, CHeader); null when none matched (reported). */
    const Import *import = nullptr;

    /** The line as `cove deps` prints it and messages quote it, without `;`: `export a::b`, `export { a, m::b }`. */
    std::string text() const;
};

/** The parsed import section of one file. */
struct ImportSection {
    std::vector<Import> imports;

    /** The export lines, after the imports (spec 2.1, 2.2). */
    std::vector<Export> exports;

    /** The offset after the section's last `;`, its export lines' included; 0 for a file with neither. */
    uint32_t end = 0;

    /**
     * The scanner's words of the import section's grammar, in order, for cove check --index: the `import` and `export`
     * that start a line, `c` before a header, `as` before an alias, `link` and `pkg` before their strings.
     */
    std::vector<Token> words;

    /** Every comment up to the first token after the section, in order; one inside a line may be there twice. */
    std::vector<Comment> comments;
};

/**
 * Read a file's import section without lexing the rest of the file (spec 2.1).
 *
 * The section ends at the first token that is not part of an `import` statement or an export line. A later `import`
 * or `export` is diagnosed by the parser.
 *
 * @param file - file to scan.
 * @param out - receives the imports and the export lines, each export line attached to the import line it names.
 * @returns false if the section is malformed; the error is already reported.
 */
bool scan_import_section(const SourceFile &file, ImportSection &out);

/**
 * A text that compares as `name` does among sorted names: by bytes, so uppercase, `_`, lowercase, but a run of digits
 * by its value, as int8_t before int16_t; names that differ only in leading zeros by bytes.
 */
std::string name_order(const std::string &name);

/**
 * Where the module `name` stands among others, in sorted imports and in the order their C headers are read: std's
 * modules (0), ext's (1), others (2), each by name_order.
 */
std::pair<int, std::string> module_place(const std::string &name);

/**
 * The bytes of each import, then of each export line, of `file` with the line's comments: before it on its source line,
 * after its `;` with no code after them, and the `//` ones directly above it, but not above the first import, where
 * they may be about the file.
 */
std::vector<ByteSpan> import_lines(const SourceFile &file, const ImportSection &section);

/**
 * The part of a file from its first import line, or the heading above it, to its last import or export line, sorted.
 * The text starts with a line break where a blank line must be added above it.
 */
struct SortedImports {
    uint32_t begin = 0;
    uint32_t end = 0;
    std::string text;
};

/** Sort the import section `section` of `file`, which has an import (docs/build/commands.md, Sorting imports). */
SortedImports sorted_imports(const SourceFile &file, const ImportSection &section);

/** Join module path segments with `separator`. */
std::string join_path(const std::vector<std::string> &segments, const std::string &separator);

/** The package a checked `pkg` requirement names: its text up to the first space, "simdutf" for "simdutf >= 9.5". */
std::string requirement_package(const std::string &requirement);

} // namespace cove
