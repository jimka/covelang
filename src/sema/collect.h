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
    ModuleTypeOracle(const Program &program, const Module &module, CReader &reader)
        : _program(program), _module(module), _reader(reader) {}

    bool names_type(std::string_view module, std::string_view name, std::optional<uint32_t> line) const override;
    bool names_generic_function(std::string_view module, std::string_view name) const override;
    const CName *function_macro(std::string_view module, std::string_view name,
                                std::optional<uint32_t> line) const override;
    std::vector<MacroRole> macro_roles(const CName &macro, std::string_view name, const std::string &shape,
                                       std::optional<uint32_t> line) const override;
    const MacroAnswer *macro_call(std::string_view module, std::string_view name, std::optional<uint32_t> line,
                                  const std::string &text) const override;
    bool macro_declares_at_file_scope(std::string_view module, std::string_view name, std::optional<uint32_t> line,
                                      const std::string &text) const override;

private:
    /** The macro `name` of the module's C file in effect on `line` of the `.c`, none for a header (macro_at). */
    MacroAt macro_here(const std::string &name, std::optional<uint32_t> line) const;

    const Program &_program;
    const Module &_module;
    CReader &_reader;
};

} // namespace cove
