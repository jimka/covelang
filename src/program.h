// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <algorithm>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <unordered_set>
#include <vector>

#include "lex/lexer.h"
#include "modules/imports.h"
#include "parse/ast.h"
#include "sema/c_headers.h"
#include "sema/impls.h"
#include "sema/symbols.h"
#include "sema/types.h"

namespace cove {

/** What name resolution leaves for report_names to report (spec 2.4). */
enum class NameProblem : uint8_t {
    Unknown,          // nothing the frontend sees declares it: the C compiler decides
    TooEarly,         // used before the module's own preprocessor line that brings it
    WrongKind,        // a C type used as a value, or a C value used as a type
    NotVisible,       // a warning: the module's C file declares it, but it is not visible there
    NotInCFile,       // a tag that only other modules' C files declare
    OwnLineInHeader,  // a name of an own preprocessor line, printed into C other modules read
    OwnLineInPlace,   // a name of an own line kept in place, printed before the module's code
    MacroReplacesName,  // a local or parameter spelled like a macro of the module's own `#define`
};

/** Where the generated C prints what name resolution is resolving, which decides the C it sees (spec 2.4). */
enum class Printed : uint8_t {
    InPlace,        // a function body, a file-scope initializer, a `static_assert`: in the module's `.c`, in place
    Nowhere,        // a trait's declarations, which print no C (spec 3.3)
    Ahead,          // the types of a `static` declaration: at the top of the module's `.c`
    ModuleHeader,   // the types of an exported declaration, in the module's header
    ImplSignature,  // an impl's head and its functions' signatures, in the module's header too
    TypesHeader,    // a type definition, in the types header of the module's import cycle
};

/** One name resolution could not place, in source order within its module. */
struct NameFinding {
    const NamePath *path = nullptr;  // null for MacroReplacesName, whose name is `local`
    bool as_type = false;
    NameProblem problem = NameProblem::Unknown;

    /** The finding is about `struct X`, `union X` or `enum X` (NotVisible, NotInCFile). */
    bool is_tag = false;
    TagKind tag_kind = TagKind::Struct;

    /** OwnLineInHeader: where Cove prints the name. */
    Printed printed = Printed::InPlace;

    /** MacroReplacesName: the local or parameter. */
    Ident local{};
};

struct Module;

/** One `import c` line of a module's C file, and the module whose line it is (spec 2.4). */
struct CHeaderLine {
    const Import *import = nullptr;
    const Module *module = nullptr;
};

/** One `.cove` file and everything the pipeline derives from it. Modules are owned by Program and never move. */
struct Module {
    int index = 0;

    /** `net::http`. */
    std::string name;

    /** `net__http`, the prefix of this module's mangled symbols (spec 3.6). */
    std::string mangle_prefix;

    std::unique_ptr<SourceFile> file;
    ImportSection imports;

    /**
     * The modules this module re-exports with `export import`, with or without a list, those they re-export, and so
     * on, each once and never itself (spec 2.2); set by the import pre-pass. Impl scope, `*` imports (spec 2.5) and the
     * backend's includes use it; the C fold follows each line's list instead.
     */
    std::vector<Module *> reexports;

    /** Tokens after the import section. */
    std::vector<Token> tokens;

    /** Its index in Program::build_order: the import cycle it belongs to, or itself; set by finish_graph. */
    size_t component = 0;

    /** The `import c` lines of its C file in the order its generated C includes them (Program::c_headers). */
    std::vector<CHeaderLine> c_file_lines;

    /** The parse of its C file, in Program::c_contexts; null when that file is empty. Set by read_c_headers. */
    const Context *c_context = nullptr;

    /**
     * Its file-scope preprocessor lines that its `.c` prints at the top, in source order, and the preprocessor line
     * that stops them, null if none: a conditional block holding Cove code, or a line inside a body (spec 2.4). Set
     * by find_hoisted_directives.
     */
    std::vector<const DeclGroup *> hoisted;
    const Token *kept_in_place = nullptr;

    /** Each preprocessor line of the file, in order: the first and last line it spans; set by lex_module. */
    std::vector<std::pair<uint32_t, uint32_t>> directive_lines;

    /**
     * Each `#include` of a C file inside a declaration or a body, a function, struct, union or enum body or an
     * initializer, which Cove reads at file scope and so cannot read at its place (spec 2.4); set by lex_module.
     * report_misplaced_includes reports each one the preprocessor does not skip, ahead of libclang's errors.
     */
    std::vector<Loc> misplaced_includes;

    /**
     * The runs of lines the preprocessor skips (spec 2.4): per run, the indexes into directive_lines of the
     * preprocessor line that starts it and the one that ends it; set by read_c_headers.
     */
    std::vector<std::pair<size_t, size_t>> skipped;

    /** True if the preprocessor skips `line`: it lies strictly between the two preprocessor lines of a skipped run. */
    bool is_skipped(uint32_t line) const {
        return is_skipped(line, skipped);
    }

    /** True if `line` lies strictly between the two preprocessor lines of one of `runs`, given as `skipped` is. */
    bool is_skipped(uint32_t line, const std::vector<std::pair<size_t, size_t>> &runs) const {
        auto inside = [&](const std::pair<size_t, size_t> &run) {
            return line > directive_lines[run.first].second && line < directive_lines[run.second].first;
        };

        return std::ranges::any_of(runs, inside);
    }

    /** True if the preprocessor line `directive`, an index into directive_lines, is one of `hoisted`. */
    bool is_hoisted(uint32_t directive) const {
        uint32_t line = directive_lines[directive].first;

        return std::ranges::any_of(hoisted, [&](const DeclGroup *group) { return group->loc.line == line; });
    }

    /** The names name resolution could not place; report_names reports them. */
    std::vector<NameFinding> name_findings;

    Ast ast;
    ModuleScope scope;

    /** The C names this module sees: its own `import c` headers' and its direct imports' exported ones (spec 2.2). */
    CDeclarations c_visible;

    /**
     * The C names its own `import c` headers bring, and what the modules it re-exports pass on (all their exports, or
     * the names a list gives), which importers see and `m::name` reaches (spec 2.2, 2.5).
     */
    CDeclarations c_exported;

    /**
     * The C names it passes on through an `export import` list, and those that each module it re-exports whole passes
     * on so: names warn_c_names leaves quiet in its importers.
     */
    std::unordered_set<std::string> c_listed;

    /** Found in the source root, not in COVE_PATH or the system directory (spec 2.6): strict C visibility applies. */
    bool in_source_root = false;

    /** A test file of a test build (spec 7.8), which reaches every module's statics (spec 7.9); set by load_tests. */
    bool is_test_file = false;
};

/** A library or a pkg-config package that an `import c` names (spec 2.4). */
struct LinkItem {
    std::string name;

    /** True for a package of a `pkg` clause, false for a library of a `link` clause. */
    bool is_package = false;

    bool operator==(const LinkItem &) const = default;
};

/** What the tests of a test build mock (spec 7.9), and the hooks the printed C uses. */
struct Mocks {
    /** Mocks have hooks: cove test without --release, set by the driver. */
    bool hooks = false;

    /** The mocked Cove functions with a body, whose definitions test their hooks. */
    std::unordered_set<const Symbol *> functions;

    /** The C names of the mocked C functions and bindings, whose uses in Cove code test their hooks. */
    std::unordered_set<std::string> c_functions;

    /** std::test's file, whose code tests no hook, so that a check reports under any mock. */
    const SourceFile *unmocked = nullptr;

    /** Every hook the printed C uses, which the types header declares and the generated main defines. */
    std::set<std::string> used_hooks;

    /** How many adapters of fakes with several results were printed, which numbers the next. */
    size_t adapters = 0;
};

struct Program {
    /**
     * The source root, then each other search directory that supplied a module, in the order first used (spec 2.6).
     * The C compiler searches each for headers.
     */
    std::vector<std::string> module_dirs;

    std::vector<std::unique_ptr<Module>> modules;
    Module *entry = nullptr;

    /** The entries of a test build, the test files `cove test` found (spec 7.8); empty in every other command. */
    std::vector<Module *> test_modules;

    /** The `[[test]]` functions of a test build, by test module, then in source order; filled by collect_tests. */
    std::vector<const Symbol *> tests;

    /** Whether this is the program `cove test` builds. */
    bool is_test_build() const { return !test_modules.empty(); }

    /**
     * Strongly connected components of the import graph, dependencies first. Modules in one component import each
     * other in a cycle, which is allowed (spec 2.3).
     */
    std::vector<std::vector<Module *>> build_order;

    /** Semantic types made by the type checker; Expr::sem points into it. */
    TypeTable types;

    /** Every impl block, by struct type (spec 3); filled by declaration collection. */
    ImplTable impls;

    /** The mocks of a test build (spec 7.9); empty in every other build. */
    Mocks mocks;

    /** Every name a header defines as a macro: a C struct member by such a name is C, as `sa_handler` is in POSIX. */
    std::unordered_set<std::string> c_macros;

    /** Every parse of a module's C file, by its key (HeaderReader::context); filled by read_c_headers. */
    std::map<std::string, Context> c_contexts;

    /**
     * The first line of `cove-c-headers.cache` as this run read or wrote it, which the C names probe's cache depends
     * on; `none` when no module has a C file to read, empty when the header cache is off.
     */
    std::string c_headers_digest;

    /** Read the source root's `import c` headers with strict visibility (spec 2.4): the default, set by the driver. */
    bool strict_c_visibility = false;

    /** Warn at each use of a C name in the source root's modules but test files (warn_c_names); set by the driver. */
    bool warn_c_names = false;

    /** Warn at each unused import, entry or `*` of source-root modules (warn_unused_imports); set by the driver. */
    bool warn_unused_imports = false;

    /** The architecture whose target files the import pre-pass picks (spec 2.7), set by the driver; empty picks none. */
    std::string target_arch;

    /**
     * The components the modules of `component` import, other than itself, each once, in the order the modules and
     * their imports come: whose types headers its own includes (spec 2.4).
     */
    std::vector<size_t> dependencies(size_t component) const;

    /**
     * The `import c` lines of the C file of each module of `component`: depth first through `dependencies`, a
     * component's dependencies before its own lines, each header once, at its first line (spec 2.4).
     */
    std::vector<CHeaderLine> c_headers(size_t component) const;

    /**
     * The libraries of `import c … link` and the packages of `pkg` (spec 2.4), each once, importers' before their
     * imports', and within one import its libraries before its packages.
     */
    std::vector<LinkItem> link_items() const;
};

} // namespace cove
