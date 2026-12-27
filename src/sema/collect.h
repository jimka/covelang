// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include "parse/parser.h"
#include "program.h"

namespace cove {

/**
 * Declaration collection (architecture stage 3).
 *
 * Builds every module's symbol table from its top-level declarations, binds each file's imports (spec 2.5), assigns
 * mangled C names (spec 3.6) and checks the whole program for clashing names. Runs after pass 1 has parsed all
 * modules' declarations, so cycles and use-before-declaration work (spec 2.3).
 *
 * @returns false if any error was reported.
 */
bool collect_declarations(Program &program);

/** Every symbol with a C name, traits left out, by module and then source order. */
std::vector<Symbol *> printed_symbols(const Program &program);

/**
 * Set what a doc statement's entry names (spec 2.8): `c_name`, or for a tag `tag`, each null where nothing has it, and
 * the field of a member, of its tag or of the struct or union its typedef names.
 */
void find_c_doc_entry(const CName *c_name, TagInfo *tag, CDocEntry &entry);

/**
 * The key a `cdoc` line gives a found entry, in its name space of C (C23 6.2.3): a member after the name of its struct
 * or union (TagInfo::name, `struct pair.b`, `box_t.q`), a tag after its keyword, any other name as it is (spec 2.8).
 */
std::string c_doc_key(const CDocEntry &entry);

/** How a symbol is described in diagnostics: "function 'f'", "trait 'Measure'", "function 'Vec2::new'". */
std::string describe_symbol(const Symbol &sym);

/**
 * Bind each import's module qualifier, `geo` of `import geo;`, from Import::target (spec 2.5), before pass 1, so the
 * parser can read `geo::NAME` as the C names and macros geo exports.
 *
 * @returns false after reporting a qualifier bound twice.
 */
bool bind_import_modules(Module &module);

/**
 * Type-name knowledge for parsing, answered from a module's collected scope, then from the C names it sees, typedefs
 * and macros naming a type, then from the rest of its C file, which its generated C includes (spec 2.4). Before
 * declaration collection (pass 1) the module's scope is empty, so it answers from the C names and the import
 * qualifiers; pass 1's answers are checked in pass 2 (parse_module_expressions).
 */
class ModuleTypeOracle : public TypeOracle {
public:
    ModuleTypeOracle(const Module &module, CReader &reader) : _module(module), _reader(reader) {}

    bool names_type(std::string_view module, std::string_view name, bool called) const override;
    bool names_generic(std::string_view module, std::string_view name) const override;
    bool declares(std::string_view module, std::string_view name) const override;
    const CName *function_macro(std::string_view module, std::string_view name) const override;
    std::vector<MacroRole> macro_roles(std::string_view name, const std::vector<std::string> &pieces) const override;
    const MacroAnswer *macro_call(std::string_view module, std::string_view name, const std::string &text,
                                  const MacroPieces &pieces, const LocalIsType &local_is_type) const override;
    bool macro_declares_at_file_scope(std::string_view module, std::string_view name,
                                      const std::string &text) const override;

private:
    const Module &_module;
    CReader &_reader;
};

} // namespace cove
