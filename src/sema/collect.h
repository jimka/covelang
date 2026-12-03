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

/**
 * Type-name knowledge for parsing, answered from a module's collected scope, then from the C names it sees, typedefs
 * and macros naming a type, then from those of every C file of the program, which the generated C sees (spec 2.4).
 * Before declaration collection (pass 1) the module's scope is empty, so it answers from the C names.
 */
class ModuleTypeOracle : public TypeOracle {
public:
    /** @param c_type_names - Program::c_type_names. */
    ModuleTypeOracle(const Module &module, const std::unordered_set<std::string> &c_type_names)
        : _module(module), _c_type_names(c_type_names) {}

    bool names_type(std::string_view module, std::string_view name) const override;
    bool names_generic_function(std::string_view module, std::string_view name) const override;

private:
    const Module &_module;
    const std::unordered_set<std::string> &_c_type_names;
};

} // namespace cove
