// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <algorithm>
#include <array>
#include <deque>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <tuple>
#include <unordered_map>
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
    MacroReplacesName,  // a local, parameter, label or field spelled like a macro of the module's C file
    UntoldArgument,     // a warning: libclang cannot tell how a call uses a name argument, left to the C compiler
    UndefinedMacro,     // a macro that an `#undef` of the file removes, with no declaration of its name behind it
};

/** What the C compiler says of a name the frontend could not find (probe_c_names). */
enum class CAnswer : uint8_t { Known, Unknown, CannotTell };

/** Where the generated C prints what name resolution is resolving, which decides the C it sees (spec 2.4). */
enum class Printed : uint8_t {
    InPlace,        // a function body, a file-scope initializer, a `static_assert`: in the module's `.c`, in place
    Nowhere,        // a trait's declarations, which print no C (spec 3.3)
    Ahead,          // the types of a `static` declaration: at the top of the module's `.c`
    ModuleHeader,   // the types of an exported declaration, in the module's header
    ImplSignature,  // an impl's head and its functions' signatures, in the module's header too
    TypesHeader,    // a type definition, in the types header of the module's import cycle
    CopyPrototype,  // the type arguments of a generic function's call, in its copy's prototype: as Ahead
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

    /** MacroReplacesName: the local, parameter, label or field, and the macro that replaces it. */
    Ident local{};
    const CName *macro = nullptr;

    /** MacroReplacesName: a field's name, or a function-like macro's at a `name(` declarator. */
    bool field = false;
    bool called = false;

    /** UntoldArgument: the call's callee. */
    const NamePath *callee = nullptr;

    /** TooEarly, OwnLineInHeader, OwnLineInPlace and UndefinedMacro: the own preprocessor line its message names. */
    uint32_t line = 0;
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

    /** The parse of its C file, in Program::c_contexts; null when that file is empty. Set by CReader::read. */
    const Context *c_context = nullptr;

    /**
     * Its file-scope preprocessor lines that its `.c` prints at the top, in source order, and the preprocessor line
     * that stops them, null if none: the first line inside a body (spec 2.4). Set by find_hoisted_directives and
     * find_hoisted_lines.
     */
    std::vector<const DeclGroup *> hoisted;
    const Token *kept_in_place = nullptr;

    /**
     * Each preprocessor line of `tokens`, in order: the first and last line it spans; set by lex_module, and by
     * drop_skipped_lines to the lines it keeps.
     */
    std::vector<std::pair<uint32_t, uint32_t>> directive_lines;

    /** Beside directive_lines: the place of the word after each line's own name, `WIDE` of `#define WIDE 3`. */
    std::vector<Loc> directive_names;

    /** Every comment of its file after its import section's last `;`, in order; set by lex_module. */
    std::vector<Comment> comments;

    /** The tokens drop_skipped_lines removed: the lines the build skips and the decided conditionals (spec 2.4). */
    std::vector<Token> skipped_tokens;

    /** Each run of lines the build skips, by its first and last line (spec 2.4); set by drop_skipped_lines. */
    std::vector<std::pair<uint32_t, uint32_t>> skipped;

    /**
     * Per preprocessor line of directive_lines: printed at the top of its `.c`, a `#define`, `#undef`, `#include`,
     * `#error` or `#warning` at file scope before kept_in_place (spec 2.4). Set by find_hoisted_lines.
     */
    std::vector<bool> directive_hoisted;

    /**
     * Per preprocessor line: a hoisted `#undef` of a name a hoisted `#define` before it defines, an error already
     * (report_redefined_macro), which macro_at leaves out. Set by find_hoisted_lines.
     */
    std::vector<bool> directive_reported;

    /** True if the preprocessor line `directive`, an index into directive_lines, is hoisted (directive_hoisted). */
    bool is_hoisted(uint32_t directive) const {
        return directive < directive_hoisted.size() && directive_hoisted[directive];
    }

    /**
     * True if the preprocessor line `directive` applies on `line` of the `.c`, 0 being its top after its hoisted lines:
     * hoisted or above it, unless directive_reported (macro_at).
     */
    bool directive_applies(uint32_t directive, uint32_t line) const {
        bool reported = directive < directive_reported.size() && directive_reported[directive];

        return !reported && (is_hoisted(directive) || directive_lines[directive].first < line);
    }

    /**
     * Every name its generated C spells as written: its locals, parameters, labels, fields, the member names it uses
     * and the C names it uses (spec 2.4), filled by name resolution and type checking, and the names the macros of its
     * C file among them use (close_written_names).
     */
    std::set<std::string> written_names;

    /** The names name resolution could not place; report_names reports them. */
    std::vector<NameFinding> name_findings;

    /** The variables and functions macro call statements declare (spec 2.4), which LocalRef::c_name points into. */
    std::deque<CName> c_locals;

    Ast ast;
    ModuleScope scope;

    /** The C names this module sees: its own `import c` headers' and its direct imports' exported ones (spec 2.2). */
    CDeclarations c_visible;

    /** The typedefs and values of c_visible and c_exported that a macro of their name hides, for an `#undef`. */
    CDeclarations c_visible_hidden;
    CDeclarations c_exported_hidden;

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

    /** Every `.cove` file under the source root, which cove test scans for misplaced [[test]] marks; set by the driver. */
    std::vector<std::string> source_files;

    /** The files that scan read, kept for the places of its errors; set by marked_unloaded_files. */
    std::vector<std::unique_ptr<SourceFile>> scanned_files;

    /** Every path the import pre-pass looked for a module at, found or not, target files included; set by it. */
    std::vector<std::string> looked_files;

    /** Every file the C compiler's `-E` run of decide_conditionals included, system headers among them; set by it. */
    std::set<std::string> preprocessed_files;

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

    /** Every name a C file of the program defines as a macro, its own lines' included. */
    std::unordered_set<std::string> c_macros;

    /**
     * Every name a C file of the program declares, defines as a macro or tags, and the predefined macros, which
     * check_c_names compares Cove's C names with; set by CReader::read.
     */
    std::unordered_set<std::string> c_identifiers;

    /** The C names the generated C defines at file scope: filled by claim_symbol_names and the backend (spec 3.6). */
    PrintedNames printed_names;

    /** In `macros`, the built-in and predefined macros, which every translation unit sees; set by CReader::read. */
    CDeclarations predefined_macros;

    /**
     * The file that defines the macro `assert` in effect after `#include <assert.h>` with the build's flags, as
     * `CName::file` names it, which, with `CName::system`, tells the C implementation's `assert` (spec 7.4). Found only
     * once a header read defines an `assert` in a system header, so empty before, and when `<assert.h>` defines none.
     * Set by CReader::read.
     */
    std::string c_assert_file;

    /** libclang's view of the C files for the check being run, which the checker asks; set by generate_c. */
    CReader *c_reader = nullptr;

    /** Every parse of a module's C file, by its key (HeaderReader::context); filled by CReader::read. */
    std::map<std::string, Context> c_contexts;

    /**
     * Per module, by Module::index, the C compiler's answer for each query unknown_names gave, asked before type
     * checking, which gives a name only the compiler knows its reason where a type is needed (spec 2.4); empty when
     * none was asked. Set by generate_c.
     */
    std::vector<std::unordered_map<std::string, CAnswer>> c_name_answers;

    /** Why the C compiler could not answer those queries, or empty (probe_c_names). */
    std::string c_names_problem;

    /** The trait impls the bounds of each module's code found (Checker::satisfies), which unused imports reads. */
    std::unordered_map<const Module *, std::unordered_set<const ImplInfo *>> bound_impls;

    /**
     * What `<executable>.cove-names` lists, as emit_program prints them: `function` or `type`, the C name, the Cove
     * name and the definition line of each function definition and instance, each printed copy under its own C name
     * (docs/editors.md).
     */
    std::vector<std::array<std::string, 4>> debug_names;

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

    /** The target triple the C compiler gives for `-dumpmachine` with the build's flags (c_target), set by the driver. */
    std::string target_triple;

    /** Why the C compiler gave no target triple, which an import of a module with a target file reports; or "". */
    std::string target_problem;

    /**
     * The components the modules of `component` import, other than itself, each once, in the order the modules and
     * their imports come: whose types headers its own includes (spec 2.4).
     */
    std::vector<size_t> dependencies(size_t component) const;

    /** Whether the types header of `component` includes that of `other`, at any depth, or is it (spec 2.4). */
    bool includes_types_of(size_t component, size_t other) const;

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

/** Add to `included` the modules `module` imports directly, then those they re-export (spec 2.2), each once. */
void add_imports(std::vector<const Module *> &included, const Module &module);

} // namespace cove
