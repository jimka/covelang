// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <functional>
#include <optional>
#include <string_view>
#include <vector>

#include "program.h"

namespace cove {

/**
 * Answers whether a file-scope name denotes a type, for the module being parsed.
 *
 * C cannot be parsed without knowing which identifiers are type names (`a * b;`, `(T)x`). Cove allows types to be
 * used before their declaration and across modules (spec 2.3), so function bodies and file-scope expressions are
 * parsed only after every module's declarations are collected; the oracle answers from that collection and from the C
 * headers.
 */
class TypeOracle {
public:
    virtual ~TypeOracle() = default;

    /**
     * True if `name` names a type at file scope: in `module` if that is not empty, else unqualified; where it is
     * `called`, before a `(`, C expands a function-like macro of it first (spec 2.4).
     */
    virtual bool names_type(std::string_view module, std::string_view name, bool called) const = 0;

    /**
     * True if `name` names a generic function or a trait at file scope: in `module` if that is not empty, else
     * unqualified (spec 8.3). It decides whether a `<` after the name starts type arguments.
     */
    virtual bool names_generic(std::string_view module, std::string_view name) const = 0;

    /** True if anything is declared as `name`: in `module` if that is not empty, else unqualified, C names included. */
    virtual bool declares(std::string_view module, std::string_view name) const = 0;

    /**
     * The function-like macro `name` of the module's C file, which C then expands at its call (spec 2.4): unqualified
     * when `module` is empty and no module-level Cove declaration names it, else one that the import
     * `module` exports and no Cove declaration of it names; null for any other.
     */
    virtual const CName *function_macro(std::string_view module, std::string_view name) const = 0;

    /**
     * The role of each of `pieces`, as written, in a call of the function_macro `name` (spec 2.4): libclang's answer
     * for a call with markers in their places, but for a macro that the call passes on, which decides the others' roles.
     */
    virtual std::vector<MacroRole> macro_roles(std::string_view name, const std::vector<std::string> &pieces) const = 0;

    using MacroPieces = std::vector<std::pair<std::string, bool>>;  // each argument, true if it starts a type name
    using LocalIsType = std::function<std::optional<bool>(const std::string &)>;  // Parser::local_is_type

    /**
     * libclang's answer for a call of `name`, `module::name` when `module` is not empty, written as `text`
     * (Parser::macro_call_text), when it is a function_macro there: an empty one when its expansion is parenthesized,
     * which is never a type or a declaration; null for any other name.
     */
    virtual const MacroAnswer *macro_call(std::string_view module, std::string_view name, const std::string &text,
                                          const MacroPieces &pieces, const LocalIsType &local_is_type) const = 0;

    /**
     * Whether the call `text` of the function_macro `name`, `module::name` when `module` is not empty, alone at file
     * scope, declares a variable or function.
     */
    virtual bool macro_declares_at_file_scope(std::string_view module, std::string_view name,
                                              const std::string &text) const = 0;
};

/**
 * Lex the module's file after its import section into Module::tokens and record its preprocessor lines in
 * Module::directive_lines; false after a lexing error or a token the supported C leaves out
 * (report_unsupported_tokens), already reported.
 */
bool lex_module(Module &module);

/**
 * Remove from `module.tokens`, into Module::skipped_tokens, its conditional preprocessor lines and the lines the C
 * compiler skips, as `kept` says per preprocessor line: whether the lines after it are kept (CReader::decide_lines).
 * Module::directive_lines then holds the kept preprocessor lines, and Module::skipped each run of skipped lines.
 */
void drop_skipped_lines(Module &module, const std::vector<bool> &kept);

/**
 * Pass 1: parse the tokens lex_module gave into the module's top-level declarations, recording function bodies and
 * file-scope expressions as token ranges (parse_module_expressions).
 *
 * At this point only the module's own earlier declarations and, through `oracle`, the C headers' names and the import
 * qualifiers are known, so an unknown identifier is taken as a type name wherever the grammar requires a type (the
 * start of a top-level, member or parameter declaration). C23 has no implicit int and no K&R parameter lists, so this
 * is unambiguous.
 *
 * @param oracle - file-scope type-name knowledge: before collection the C headers' names and the import qualifiers.
 * @returns false on a syntax error, already reported.
 */
bool parse_module_declarations(Module &module, const TypeOracle &oracle);

/**
 * Pass 2, first part: check the answers pass 1 had without the module's declarations and imports, then parse the
 * file-scope expressions it recorded (spec 2.3).
 *
 * @returns false after reporting a changed answer or a syntax error that stops a parse; a missing `;` or member name
 * is reported and parsing goes on, as in pass 1 (expect_semicolon).
 */
bool parse_module_expressions(Module &module, const TypeOracle &oracle);

/**
 * Pass 2, second part: parse the bodies of the module's function definitions.
 *
 * @param oracle - type-name knowledge from declaration collection.
 * @param recover - cove check: go on after a body with a syntax error, which then keeps no body (a null Decl::body), to
 * report the other bodies' errors too; without it the module's first syntax error ends its pass 2.
 * @returns false on a syntax error, already reported.
 */
bool parse_module_bodies(Module &module, const TypeOracle &oracle, bool recover);

} // namespace cove
