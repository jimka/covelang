// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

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

    /** Read the source root's `import c` headers with strict visibility (spec 2.4): the default, set by the driver. */
    bool strict_c_visibility = false;

    /** Warn at each use of a C name in the source root's modules but test files (warn_c_names); set by the driver. */
    bool warn_c_names = false;

    /** Warn at each unused import, entry or `*` of source-root modules (warn_unused_imports); set by the driver. */
    bool warn_unused_imports = false;

    /** The architecture whose target files the import pre-pass picks (spec 2.7), set by the driver; empty picks none. */
    std::string target_arch;

    /** The first `import c` of each header, across all modules in build order, imported modules first. */
    std::vector<const Import *> c_headers() const;

    /**
     * The libraries of `import c … link` and the packages of `pkg` (spec 2.4), each once, importers' before their
     * imports', and within one import its libraries before its packages.
     */
    std::vector<LinkItem> link_items() const;
};

} // namespace cove
