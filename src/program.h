#pragma once

#include <memory>
#include <string>
#include <vector>

#include "lex/lexer.h"
#include "modules/imports.h"
#include "parse/ast.h"
#include "sema/impls.h"
#include "sema/symbols.h"
#include "sema/types.h"

namespace cove {

/** One `.cove` file and everything the pipeline derives from it. Modules are owned by Program and never move. */
struct Module {
    int index = 0;

    /** Path segments relative to the source root, `net/http.cove` -> {"net", "http"}. */
    std::vector<std::string> path;

    /** `net::http`. */
    std::string name;

    /** `net__http`, the prefix of this module's mangled symbols (spec 3.6). */
    std::string mangle_prefix;

    std::unique_ptr<SourceFile> file;
    ImportSection imports;

    /** For each entry of imports.imports, the imported module; null for C headers and unresolved imports. */
    std::vector<Module *> import_targets;

    /** Directly imported modules, each listed once. */
    std::vector<Module *> deps;

    /** Tokens after the import section. */
    std::vector<Token> tokens;

    Ast ast;
    ModuleScope scope;
};

struct Program {
    std::string root;
    std::vector<std::unique_ptr<Module>> modules;
    Module *entry = nullptr;

    /**
     * Strongly connected components of the import graph, dependencies first. Modules in one component import each
     * other in a cycle, which is allowed (spec 2.3).
     */
    std::vector<std::vector<Module *>> build_order;

    /** Semantic types made by the type checker; Expr::sem points into it. */
    TypeTable types;

    /** Every impl block, by struct type (spec 3); filled by declaration collection. */
    ImplTable impls;

    /** The C headers named by `import c`, across all modules, without duplicates, in first-seen order. */
    std::vector<std::string> c_headers() const;
};

} // namespace cove
