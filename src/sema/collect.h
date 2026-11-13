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
 * Type-name knowledge for parsing, answered from a module's collected scope, then from the C headers' typedef names.
 * Before declaration collection (pass 1) the module's scope is empty, so it answers from the C headers alone.
 */
class ModuleTypeOracle : public TypeOracle {
public:
    ModuleTypeOracle(const Module &module, const CDeclarations &c_declarations)
        : _module(module), _c_declarations(c_declarations) {}

    bool names_type(std::string_view module, std::string_view name) const override;

private:
    const Module &_module;
    const CDeclarations &_c_declarations;
};

} // namespace cove
