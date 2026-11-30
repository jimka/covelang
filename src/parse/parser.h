// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <string_view>
#include <vector>

#include "program.h"

namespace cove {

/**
 * Answers whether a file-scope name denotes a type, for the module being parsed.
 *
 * C cannot be parsed without knowing which identifiers are type names (`a * b;`, `(T)x`). Cove allows types to be
 * used before their declaration and across modules (spec 2.3), so function bodies are parsed only after every
 * module's declarations are collected; the oracle answers from that collection and from the C headers.
 */
class TypeOracle {
public:
    virtual ~TypeOracle() = default;

    /** True if `name` names a type at file scope: in `module` if that is not empty, else unqualified. */
    virtual bool names_type(std::string_view module, std::string_view name) const = 0;

    /**
     * True if `name` names a generic function at file scope: in `module` if that is not empty, else unqualified (spec
     * 8.3). It decides whether a `<` after the name starts type arguments.
     */
    virtual bool names_generic_function(std::string_view module, std::string_view name) const = 0;
};

/**
 * Lex the module's file after its import section into Module::tokens and record its preprocessor lines in
 * Module::directive_lines; false after a lexing error, already reported.
 */
bool lex_module(Module &module);

/**
 * Pass 1: parse the tokens lex_module gave into the module's top-level declarations, recording function bodies as
 * token ranges.
 *
 * At this point only the module's own earlier declarations and, through `oracle`, the C headers' typedef names are
 * known, so an unknown identifier is taken as a type name wherever the grammar requires a type (the start of a
 * top-level, member or parameter declaration). C23 has no implicit int and no K&R parameter lists, so this is
 * unambiguous.
 *
 * @param oracle - type-name knowledge; before collection it knows only the C headers.
 * @returns false on a syntax error, already reported.
 */
bool parse_module_declarations(Module &module, const TypeOracle &oracle);

/**
 * Pass 2: parse the bodies of the module's function definitions.
 *
 * @param oracle - type-name knowledge from declaration collection.
 * @param recover - cove check: go on after a body with a syntax error, which then keeps no body (a null Decl::body), to
 * report the other bodies' errors too; without it the module's first syntax error ends its pass 2.
 * @returns false on a syntax error, already reported.
 */
bool parse_module_bodies(Module &module, const TypeOracle &oracle, bool recover);

} // namespace cove
