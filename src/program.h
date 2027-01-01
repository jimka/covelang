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
#include <variant>
#include <vector>

#include "lex/lexer.h"
#include "modules/imports.h"
#include "parse/ast.h"
#include "sema/c_headers.h"
#include "sema/copies.h"
#include "sema/definition_order.h"
#include "sema/impls.h"
#include "sema/symbols.h"
#include "sema/types.h"
#include "support/diag.h"

namespace cove {

class ModuleNames;

/** What name resolution leaves for report_names to report (spec 2.4). */
enum class NameProblem : uint8_t {
    Unknown,            // nothing the frontend sees declares it: the C compiler decides
    WrongKind,          // a C type used as a value, or a C value used as a type
    Unexpanded,         // a function-like macro not followed by `(`, which C does not expand, that hides nothing
    NotVisible,         // a warning: the module's C file declares it, but it is not visible there
    Replaced,           // a warning: C reads a record the module does not see in place of one it sees
    NotInCFile,         // a tag that only other modules' C files declare
    MacroReplacesName,  // a local, parameter, label or field spelled like a macro of the module's C file
    UntoldArgument,     // a warning: libclang cannot tell how a call uses a name argument, left to the C compiler
};

/** What libclang says of a name the frontend could not find (c_name_answer): Builtin for a clang builtin. */
enum class CAnswer : uint8_t { Known, Unknown, CannotTell, Builtin };

/** Where the generated C prints what name resolution is resolving, which decides the C it sees (spec 2.4). */
enum class Printed : uint8_t {
    InPlace,        // the module's `.c`: a function body, an initializer, a `static_assert`, a `static` declaration's types
    Nowhere,        // a trait's declarations, which print no C (spec 3.3)
    ModuleHeader,   // the types of an exported declaration, in the module's header
    ImplSignature,  // an impl's head and its functions' signatures, in the module's header too
    TypesHeader,    // a type definition, in the types header of the module's import cycle
    Constant,       // a file-scope constexpr object: the types header or its `.c`, which place_constants decides
};

/** What a name is used as, which decides the kinds of declaration that can stand there (fits). */
enum class NameUse : uint8_t {
    Any,     // in an import or export list
    Value,   // in an expression, or where `sizeof` or a macro takes a type
    Read,    // in an expression, for its value
    Callee,  // called
    Field,   // a designator
    Type,    // where a type is needed
    Struct,  // the type an impl is on
    Head,    // the first name before `::`
    Trait,   // an impl's trait, or a bound
};

/** A use of a macro: a name or a call, or a type. */
struct ExpandedUse {
    const Expr *expr = nullptr;
    const Type *type = nullptr;
};

/**
 * A deferred statement that uses macros (spec 7.12): `stmt`, the `defer`, its uses, and the names declared later that
 * its copies see, a tag with `true`. Resolution records it, for Checker::check_captures.
 */
struct MacroDefer {
    const Stmt *stmt = nullptr;
    std::vector<ExpandedUse> uses{};
    std::vector<std::pair<Ident, bool>> later{};
};

/** A local, `name`, that hides an exported method's C name from its place to the offset `end` (Program::exported_methods). */
struct HidingLocal {
    Ident name;
    uint32_t end = UINT32_MAX;
};

/** One name resolution could not place, in source order within its module. */
struct NameFinding {
    const NamePath *path = nullptr;  // null for MacroReplacesName, whose name is `local`
    bool as_type = false;
    NameProblem problem = NameProblem::Unknown;

    /** The finding is about `struct X`, `union X` or `enum X` (NotVisible, NotInCFile). */
    bool is_tag = false;
    TagKind tag_kind = TagKind::Struct;

    /** MacroReplacesName: the local, parameter, label or field, and the macro that replaces it. */
    Ident local{};
    const CName *macro = nullptr;

    /** MacroReplacesName: a field's name. `called`: a function-like macro of the name expands there. */
    bool field = false;
    bool called = false;

    /** What the name is used as: Type, Callee, Read or, for the operand of `sizeof`, Value. */
    NameUse use = NameUse::Read;

    /**
     * Unknown: the locals in scope that the name may be a misspelling of, and the variable whose declaration holds
     * it, or none for one that cannot stand there, which hides a declaration of its name all the same.
     */
    std::map<std::string, Binding> near{};

    /** UntoldArgument: the call's callee. */
    const NamePath *callee = nullptr;

    /** Unknown: of a `_`, its statement's `_ = f()` that means `(void)f()` (Checker::note_discard). */
    const Expr *discards = nullptr;
};

struct Module;

/** One `import c` line of a module's C file, and the module whose line it is (spec 2.4). */
struct CHeaderLine {
    const Import *import = nullptr;
    const Module *module = nullptr;
};

/** What cove fmt (src/format/format.cpp) cannot tell from a token's spelling; set by the parser. */
enum class TokenRole : uint8_t {
    Other,      // the spelling and the tokens beside it decide
    Prefix,     // a prefix operator: & * + - ++ -- ! ~ (C23 6.5.3)
    Pointer,    // the * of a declarator or a type name
    CastClose,  // the ) of a cast, or of a compound literal's type
    Angle,      // a <, > or >> of type parameters, type arguments or a lane count
    Tight,      // the : of x[a:b], the , of float<3,4>
    Spaced,     // the : of ?:, of a bit-field and of an enum's fixed type, the ( of a parenthesized declarator or a
                // return type list
    Block,      // the { of a compound statement, or of a struct, union, enum, impl or trait body
    Verbatim,   // read as C's preprocessor reads it: a macro argument C looks nothing up in, an attribute's argument,
                // a type macro call's argument
};

/** The unbraced body of `if`, `else`, `for`, `while` or `do` that starts at a token. */
enum class BodyStart : uint8_t {
    None,
    Unbraced,     // cove fmt puts braces around it
    Conditional,  // not around this one, which has conditional lines of the preprocessor inside
};

/** What the parser found about one token of Module::tokens, for cove fmt. */
struct TokenMark {
    TokenRole role = TokenRole::Other;
    BodyStart body = BodyStart::None;
    bool item_start = false;   // the first token of a declaration, statement, member, enumerator, or impl or trait item,
                               // which starts a line
    bool signature_end = false;  // the last token of what an end-of-line comment documents (Parser::end_signature)
    uint8_t braces_after = 0;  // how many unbraced bodies end at this token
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
     * The modules of its import lines that its export lines name, whole or for a name, those theirs name, and so on,
     * each once and never itself (spec 2.2); set by the import pre-pass. Impl scope, `*` imports (spec 2.5) and the
     * backend's includes use it; the C fold follows each line's marks instead.
     */
    std::vector<Module *> reexports;

    /** Tokens after the import section. */
    std::vector<Token> tokens;

    /** One per token of `tokens`, filled by the parser (Parser::mark); sized by the module's first Parser. */
    std::vector<TokenMark> token_marks;

    /** The type-specifier keywords, each its index in `tokens` and the type it is part of, for cove check --index. */
    std::vector<std::pair<size_t, BuiltinKind>> type_words;

    /** The arguments of each attribute, as ranges of indexes in `tokens`: C text that nothing resolves. */
    std::vector<std::pair<size_t, size_t>> attribute_arguments;

    /** Its index in Program::build_order: the import cycle it belongs to, or itself; set by finish_graph. */
    size_t component = 0;

    /** The `import c` lines of its C file in the order its generated C includes them (Program::c_headers). */
    std::vector<CHeaderLine> c_file_lines;

    /** The parse of its C file, in Program::c_contexts. Set by CReader::read. */
    const Context *c_context = nullptr;

    /**
     * Each preprocessor line of `tokens`, in order: the first and last line it spans; set by lex_module, and by
     * drop_skipped_lines to the lines it keeps.
     */
    std::vector<std::pair<uint32_t, uint32_t>> directive_lines;

    /** Every comment of its file after its import section's last `;`, in order; set by lex_module. */
    std::vector<Comment> comments;

    /** Its module doc comment (module_doc_comment), from the comments before its first token; set by lex_module. */
    TextRange doc;

    /** The tokens drop_skipped_lines removed: the lines the build skips and the decided conditionals (spec 2.4). */
    std::vector<Token> skipped_tokens;

    /** Each run of lines the build skips, by its first and last line (spec 2.4); set by drop_skipped_lines. */
    std::vector<std::pair<uint32_t, uint32_t>> skipped;

    /**
     * Every name its generated C spells as written: its locals, parameters, labels, fields, the member names it uses
     * and the C names it uses (spec 2.4), filled by name resolution and type checking, and the names the macros of its
     * C file among them use (close_written_names).
     */
    std::set<std::string> written_names;

    /** The names name resolution could not place; report_names reports them. */
    std::vector<NameFinding> name_findings;

    /** The names in arguments that a macro's expansion leaves out, bound, for the index (note_dropped_names). */
    std::vector<NamePath> dropped_names;

    /** The variables and functions macro call statements declare (spec 2.4), which Binding::c_name points into. */
    std::deque<CName> c_locals;

    /** The tags that macro calls in its functions declare, each name bound to one of c_locals with the type (2.4). */
    std::deque<TagDecl> c_local_tags;

    /** The deferred statements that use macros (Checker::check_captures), all with exported_methods; stable places. */
    std::deque<MacroDefer> macro_defers;

    /** Its locals that hide an exported method's C name, for Checker::check_method_names. */
    std::deque<HidingLocal> hiding_locals;

    Ast ast;
    ModuleScope scope;

    /** The declarations its header and its `.c` start with, in the order C needs, set by order_definitions. */
    std::vector<OrderedDeclaration> header_declarations;
    std::vector<OrderedDeclaration> source_declarations;

    /**
     * The keys of the C names and tags it passes on, each with the headers it comes through: those of its own headers
     * its `export c` lines and export lists name, and what the import lines its export lines name pass on, which
     * importers see and `m::name` reaches (spec 2.2, 2.5). Views of the C files' and the import lines' strings.
     */
    std::unordered_map<std::string_view, std::set<std::string_view>> c_exposed;

    /** The answers of c_meaning about its C file, by key; empty until CReader::read has filled every c_exposed. */
    mutable std::unordered_map<std::string, CMeaning> c_meanings;

    /** By another module and the two records, what its C file reads otherwise than that module's (passed_other). */
    mutable std::map<std::tuple<const Module *, const CName *, const CName *>, std::optional<PassedOther>> c_differing;

    /**
     * The C names an export list passes on, and those that each module it passes on whole passes on so: names
     * warn_c_names leaves quiet in its importers.
     */
    std::unordered_set<std::string> c_listed;

    /** Found in the source root, not in COVE_PATH or the system directory (spec 2.6): strict C visibility applies. */
    bool in_source_root = false;

    /**
     * A test file (spec 7.8): a module of a project's source root whose name ends in `_test`, in every build of the
     * project, never in a single file's build; set by add_module (test_module). is_test_file marks a test build's
     * entries.
     */
    bool is_test_module = false;

    /** A test file of a test build (spec 7.8), which reaches every module's statics (spec 7.9); set by load_tests. */
    bool is_test_file = false;
};

/** A library or a pkg-config package that an `import c` names (spec 2.4). */
struct LinkItem {
    /** The library's name, or the package's, which keys its [pkg.<name>] table. */
    std::string name;

    /** For a package, each requirement its `pkg` clauses give, once each, as written: {"simdutf >= 9.5"}. */
    std::vector<std::string> requirements;

    /** True for a package of a `pkg` clause, false for a library of a `link` clause. */
    bool is_package = false;
};

/** A C name a doc statement documents (spec 2.8). */
struct DocumentedC {
    const Module *module = nullptr;
    const CDoc *statement = nullptr;
    const CDocEntry *entry = nullptr;
};

/** What the tests of a test build mock beside Decl::is_mocked (spec 7.9), and the hooks the printed C uses. */
struct Mocks {
    /** Mocks have hooks: cove test without --release, set by the driver. */
    bool hooks = false;

    /** The C names of the mocked C functions and bindings, whose uses in Cove code test their hooks. */
    std::unordered_set<std::string> c_functions;

    /** std::test's file, whose code tests no hook, so that a check reports under any mock. */
    const SourceFile *unmocked = nullptr;

    /** Every hook the printed C uses, which the types header declares and the generated main defines. */
    std::set<std::string> used_hooks;

    /** How many adapters of fakes with several results were printed, which numbers the next. */
    size_t adapters = 0;
};

/** A set's copy of a `[[cpu]]` function, which the gain warning compares with the flags' copy (spec 7.18). */
struct CpuCopy {
    Loc loc;                 // the `[[cpu]]` attribute's place
    std::string function;    // the function's name as written, `scale`
    std::string set;         // the set as DeclDetails::cpu_sets holds it, `avx2,bmi2`
    std::string copy;        // the set's copy's C name, `geo__scale__cpu_avx2__`
    std::string flags_copy;  // the flags' copy's C name, `geo__scale__cpu__`
};

/**
 * The settings of a build that decide how its modules are found and read, set by the driver. A program read beside the
 * build's own, as check_unloaded_files and ModuleNames load one, takes them whole.
 */
struct BuildSettings {
    /**
     * Built from a project's `source/`, not from a file named on the command line: only a project has test files
     * (spec 7.8); set by the driver.
     */
    bool project_build = false;

    /** Read the source root's `import c` headers with strict visibility (spec 2.4): the default, set by the driver. */
    bool strict_c_visibility = false;

    /** The architecture whose target files the import pre-pass picks (spec 2.7), set by the driver; empty picks none. */
    std::string target_arch;

    /** The target triple libclang gives for the build's flags (c_target), set by the driver. */
    std::string target_triple;

    /** Why libclang gave no target triple, which an import of a module with a target file reports; or "". */
    std::string target_problem;
};

struct Program : BuildSettings {
    /**
     * The source root, then each other search directory that supplied a module, in the order first used (spec 2.6).
     * The C compiler searches each for headers.
     */
    std::vector<std::string> module_dirs;

    /** The source root, then each library directory, in search order (spec 2.6); set when the program is loaded. */
    std::vector<std::string> search_dirs;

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

    /**
     * Every file a parse included that no Context::files lists, system headers among them, which --watch watches: those
     * of each question HeaderReader::ask keeps for the run only, and what the program check_unloaded_files loads read.
     */
    std::set<std::string> preprocessed_files;

    /** Whether this is the program `cove test` builds. */
    bool is_test_build() const { return !test_modules.empty(); }

    /**
     * Strongly connected components of the import graph, dependencies first. Modules in one component import each
     * other in a cycle, which is allowed (spec 2.3).
     */
    std::vector<std::vector<Module *>> build_order;

    /**
     * Per component, by its index in build_order: whether its modules reach those of each component through their
     * imports, at any depth, itself included (includes_types_of); set by finish_graph.
     */
    std::vector<std::vector<bool>> reached_components;

    /** Semantic types made by the type checker; Expr::sem points into it. */
    TypeTable types;

    /** Every impl block, by struct type (spec 3); filled by declaration collection. */
    ImplTable impls;

    /** The `[[export]]` names of impl functions (spec 3.6), which a local may hide at a call; filled by collection. */
    std::unordered_set<std::string> exported_methods;

    /** The mocks of a test build (spec 7.9); empty in every other build. */
    Mocks mocks;

    /** Every name a C file of the program defines as a macro. */
    std::unordered_set<std::string> c_macros;

    /** The names, without a keyword, of the C tags that two C files lay out otherwise; none in most programs. */
    std::unordered_set<std::string> c_tags_read_otherwise;

    /**
     * Every name a C file of the program declares, defines as a macro or tags, and the predefined macros, which
     * check_c_names compares Cove's C names with, views of the C files' strings; set by CReader::read.
     */
    std::unordered_set<std::string_view> c_identifiers;

    /** The C names the generated C defines at file scope: filled by claim_symbol_names and find_copies (spec 3.6). */
    PrintedNames printed_names;

    /** The copies of generic functions and the instances of generic structs the C holds (spec 8.5), set by check_types. */
    Copies copies;

    /** What the types headers define, in the order C needs, set by order_definitions. */
    std::vector<TypeDefinition> type_definitions;

    /**
     * The diagnostics that wait for place_constants (spec 7.4), each with its constant: name resolution's warnings of a
     * constant's text, which hold in its types header, and the checker's errors, true, which hold where it is in place.
     */
    std::vector<std::tuple<const Symbol *, bool, Diagnostic>> placed_diagnostics;

    /** In `macros`, the built-in and predefined macros, which every translation unit sees; set by CReader::read. */
    CDeclarations predefined_macros;

    /**
     * The file that defines the macro `assert` in effect after `#include <assert.h>` with the build's flags, as
     * `CName::file` names it, which, with `CName::system`, tells the C implementation's `assert` (spec 7.4). Found only
     * once a header read defines an `assert` in a system header, so empty before, and when `<assert.h>` defines none.
     * Set by CReader::read.
     */
    std::string c_assert_file;

    /**
     * libclang's view of the C files for the check being run, which the checker asks. Set by generate_c, and by
     * ModuleNames for a program it reads, before the declarations are read, so no stage needs to test it.
     */
    CReader *c_reader = nullptr;

    /** What the modules an import could name declare, for the notes on unknown names; set by generate_c, else null. */
    ModuleNames *module_names = nullptr;

    /** Whether every module's declarations and imports are bound to their names; set by collect_declarations. */
    bool names_bound = false;

    /** What each header file declares, once per meaning, by the digest of its text (HeaderReader::seal). */
    std::unordered_map<std::string, CDeclarations> c_parts;

    /** Every parse of a module's C file, by its key (HeaderReader::context); filled by CReader::read. */
    std::map<std::string, Context> c_contexts;

    /**
     * Each C name, tag or member a doc statement documents: a name or tag by its key (CDocEntry::key), a member by
     * its declaration's place and its struct's or union's name, `file:line:col.struct pair.b` (c_doc_key), which every
     * name of its struct or union shares, as a `cdoc` line keys it; filled by declaration collection (spec 2.8).
     */
    std::map<std::string, DocumentedC> documented_c;

    /**
     * Each member in an expansion call that a function-like macro spells, with what checking it reported at its text,
     * `.m`, which emit_program reports unless printing finds C calls it (spec 2.4); a deque, as a member checked while
     * another's diagnostics are postponed is added.
     */
    std::deque<std::pair<const Expr *, std::vector<Diagnostic>>> postponed_members;

    /** Whether `cove check --index` wrote the program's index; set by generate_c. */
    bool indexed = false;

    /** Whether write_index writes only the entry's own lines, for `cove check --entry`; set by the driver. */
    bool index_entry_only = false;

    /** Whether write_index writes only the kinds of line `cove query` reads (query_reads); set by the driver. */
    bool index_for_query = false;

    /** Whether `cove fmt` parsed the program without an error and went on to format it; set by generate_c. */
    bool formatted = false;

    /** The trait impls the bounds of each module's code found (satisfies), which unused imports reads. */
    std::unordered_map<const Module *, std::unordered_set<const ImplInfo *>> bound_impls;

    /**
     * The modules whose Cove types each module's checks read a C tag of a C declaration as (Checker::view_in,
     * printed_c_tag), which unused imports reads.
     */
    std::unordered_map<const Module *, std::unordered_set<const Module *>> c_tag_owners;

    /** Each Cove enumerator's value (spec 7.13), or why Cove cannot tell it; set by Checker::decide_enums. */
    std::unordered_map<const Enumerator *, std::variant<WideInt, std::string>> enumerator_values;

    /**
     * What `<executable>.cove-names` lists, as emit_program prints them: `function` or `type`, the C name, the Cove
     * name and the definition line of each function definition and instance, each printed copy under its own C name
     * (docs/editors.md).
     */
    std::vector<std::array<std::string, 4>> debug_names;

    /**
     * Print `[[gnu::used]]` on each copy of a `[[cpu]]` function and record each set's copy in cpu_copies, so the
     * gain warning can read both copies from the program (spec 7.18): a release build for x86-64, set by the driver.
     */
    bool keep_cpu_copies = false;

    /** Each set's copy of each `[[cpu]]` function the module files define, while keep_cpu_copies (check_cpu_gains). */
    std::vector<CpuCopy> cpu_copies;

    /** Warn at each use of a C name in the source root's modules but test files (warn_c_names); set by the driver. */
    bool warn_c_names = false;

    /** Warn at each unused import, entry or `*` of source-root modules (warn_unused_imports); set by the driver. */
    bool warn_unused_imports = false;

    /** Warn at each function of source-root modules without a doc comment (warn_missing_docs); set for a check. */
    bool warn_missing_docs = false;

    /**
     * The components the modules of `component` import, other than itself, each once, in the order the modules and
     * their imports come: whose types headers its own includes (spec 2.4).
     */
    std::vector<size_t> dependencies(size_t component) const;

    /**
     * Whether the modules of `component` reach those of `other` through their imports, at any depth, or are them
     * (reached_components): then its types header includes the other's (spec 2.4).
     */
    bool includes_types_of(size_t component, size_t other) const;

    /**
     * The `import c` lines of the C file of each module of `component`: depth first through `dependencies`, a
     * component's dependencies before its own lines, each header once, at its first line (spec 2.4).
     */
    std::vector<CHeaderLine> c_headers(size_t component) const;

    /**
     * The libraries of `import c … link` and the packages of `pkg` (spec 2.4), each once, a package by name with every
     * requirement the program gives it; importers' before their imports', and within one import its libraries before
     * its packages.
     */
    std::vector<LinkItem> link_items() const;
};

/** Add to `included` the modules `module` imports directly, then those they re-export (spec 2.2), each once. */
void add_imports(std::vector<const Module *> &included, const Module &module);

} // namespace cove
