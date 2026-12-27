// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "modules/imports.h"
#include "parse/ast.h"

namespace cove {

struct Module;
struct ImplInfo;
struct SemType;

enum class SymbolKind : uint8_t {
    Function,
    Variable,
    Typedef,
    /** A struct, union or enum tag. Tags are type names in Cove (spec 7.1). */
    Tag,
    EnumConstant,
    /** A trait (spec 3.3). Traits share the module namespace but have no C symbol. */
    Trait,
};

/** A function or variable that a file-scope declaration names (Symbol::declaration_uses). */
struct DeclarationUse {
    const Symbol *sym = nullptr;
    bool initializer = false;  // named in the initializer, which only a definition prints, not in the type or signature
};

/** A top-level declaration of a module. Locals are not symbols; they keep their source names. */
struct Symbol {
    SymbolKind kind = SymbolKind::Variable;
    std::string name;
    Module *module = nullptr;
    Loc loc;

    /** The symbol's name in generated C, `a__b__name` (spec 3.6). Empty for a trait, which has no C symbol. */
    std::string c_name;

    bool is_static = false;

    /** A test build's renamed main, whose end still returns 0 as C's main does (C23 5.1.2.3.4). */
    bool was_main = false;

    /** A static a test file names (spec 7.9), which has external linkage in the test build's C. */
    bool is_reached = false;

    /**
     * Function, Variable: its module's C file declares its C name, compatibly (spec 3.6), so its module's header
     * leaves the declaration to C's; set by check_c_names.
     */
    bool c_declared = false;

    /** Function, Variable, Typedef: its one declaration (spec 2.3), and the same if it has a body or initializer. */
    Decl *decl = nullptr;
    Decl *definition = nullptr;

    /** Tag: its kind and defining specifier, if the program defines it. */
    TagKind tag_kind = TagKind::Struct;
    TagDecl *tag_def = nullptr;

    /**
     * Typedef, Tag, EnumConstant, and a file-scope `constexpr` object: the top-level group that defines it, which the
     * backend places in the types header, a constant only when is_types_header_constant.
     */
    DeclGroup *type_group = nullptr;

    /**
     * Function, Variable: the functions and variables, constants included, that its type or signature and its
     * initializer name, in order, as name resolution finds them; its module's declarations are printed in their order
     * (spec 2.3, 7.4).
     */
    std::vector<DeclarationUse> declaration_uses;

    /**
     * Variable, a file-scope `constexpr` object defined in place: the first Cove function or variable its type or
     * initializer names or impl function it calls, directly or through another constant, which keeps it out of the
     * types header (place_constants, spec 7.4).
     */
    Ident object_use;

    /** Function: the impl block that defines it, or null for a top-level function. */
    ImplInfo *impl = nullptr;

    /** Trait: its declaration. */
    TraitDecl *trait_def = nullptr;

    /** EnumConstant: its enumerator. */
    const Enumerator *enumerator = nullptr;

    /** Tag: the type of a symbol in ImplTable::type_symbols, such as the instance of `impl Stack<int>` (spec 8.6). */
    const SemType *type = nullptr;

    bool is_type() const;

    /** A generic function's or struct's type parameters (spec 8), or null for any other symbol. */
    const std::vector<TypeParam> *type_params() const;

    /** Function: the type parameters of the generic impl that defines it, or null (spec 8.6). */
    const std::vector<TypeParam> *impl_type_params() const;

    /** A generic struct, or a function with type parameters of its own or of its impl. */
    bool is_generic() const;

    /**
     * A tag with no module: a C struct an impl names (spec 3.7), in ImplTable::c_structs, or a symbol of
     * ImplTable::type_symbols (spec 8.6).
     */
    bool is_c_struct() const;

    /**
     * An exported function defined `inline`: its module's header holds a copy its calls call (spec 7.5); never one with
     * a named variadic parameter, which C compilers do not inline (spec 7.6).
     */
    bool is_exported_inline() const;

    /** A file-scope `constexpr` object: static, as its internal linkage in C makes it (spec 2.2). */
    bool is_constexpr_object() const;

    /** A file-scope `constexpr` object that its import cycle's types header defines (place_constants, spec 7.4). */
    bool is_types_header_constant() const;
};

/** True if `sym`, null for none, is the declaration `name` of std's `module`, one the compiler knows, as `Str` is. */
bool is_std(const Symbol *sym, std::string_view module, std::string_view name);

/** The file-scope `constexpr` object `group` declares, or null (spec 7.4). */
Symbol *defined_constant(const DeclGroup &group);

/** A name an import binds, a module's or unqualified a declaration's (spec 2.5): what it names and what binds it. */
struct ImportBinding {
    Symbol *sym = nullptr;  // null for a module's name

    /** The list entry that binds it; null for a module's name and one `*` brings. */
    const ImportedName *entry = nullptr;

    /** The module's or the entry's import, or each import whose `*` brings `sym`. */
    std::vector<const Import *> imports;

    /** The module that a module's name is bound to, or null for a declaration's. */
    Module *module() const { return sym == nullptr ? imports.front()->target : nullptr; }
};

/** Everything a module's file scope can see: its own symbols and the names its imports bind (spec 2.5). */
struct ModuleScope {
    std::unordered_map<std::string, std::unique_ptr<Symbol>> symbols;

    /** Module names bound by `import a::b;` (as `b`) or `import a::b as x;` (as `x`). */
    std::unordered_map<std::string, ImportBinding> module_bindings;

    /** Names bound unqualified by selective imports, `*` included (spec 2.5). */
    std::unordered_map<std::string, ImportBinding> imported;

    /** Names that `*` imports give two or more declarations for, which are errors where used unqualified (spec 2.5). */
    std::unordered_map<std::string, std::vector<Symbol *>> ambiguous_imports;

    /**
     * Functions of the impl blocks in this module (spec 3). They are not names in the module's namespace: calls find
     * them through their struct type (spec 3.4).
     */
    std::vector<std::unique_ptr<Symbol>> impl_functions;

    /** Look up one of this module's own symbols, or return null. */
    Symbol *find_own(const std::string &name) const;
};

/** What a C name the generated C defines at file scope belongs to (spec 3.6). */
struct PrintedName {
    const Symbol *owner = nullptr;      // the symbol, its results struct's too, or a copy's or instance's generic
    std::string args;                   // a copy's or instance's type arguments as C spells them; empty otherwise
    std::string what;                   // as messages name it: `function 'f'`, `the instance 'struct Box<int *>'`
    const Module *module = nullptr;     // the module messages name
    Loc loc;                            // where a clash is reported
};

/** The C names the generated C defines at file scope, tags apart from other names, as C keeps them (spec 3.6). */
class PrintedNames {
public:
    /** Record `c_name` for `name`; when another owner holds it, report the clash at `name.loc` and return false. */
    bool claim(const std::string &c_name, bool tag, PrintedName name);

private:
    std::unordered_map<std::string, PrintedName> _names;  // by `c_name`, a tag's after `tag `
};

} // namespace cove
