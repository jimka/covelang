// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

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
     * True if `name` names a type at file scope: in `module` if that is not empty, else unqualified, a C name as the C
     * that Cove prints in `scope` sees it (Parser::c_scope).
     */
    virtual bool names_type(std::string_view module, std::string_view name, MacroScope scope) const = 0;

    /**
     * True if `name` names a generic function at file scope: in `module` if that is not empty, else unqualified (spec
     * 8.3). It decides whether a `<` after the name starts type arguments.
     */
    virtual bool names_generic_function(std::string_view module, std::string_view name) const = 0;

    /**
     * The function-like macro `name` of the module's C file, which C then expands at its call (spec 2.4): unqualified
     * when `module` is empty and no module-level Cove declaration names it, the one in effect in `scope` (macro_at),
     * else one that the import `module` exports and no Cove declaration of it names; null for any other.
     */
    virtual const CName *function_macro(std::string_view module, std::string_view name, MacroScope scope) const = 0;

    /**
     * The role of each piece of a call of `macro`, a function_macro named `name` in `scope`, whose pieces
     * `shape` gives, `a` for one with tokens and `e` for an empty one (spec 2.4): CName::roles for the canonical shape,
     * one piece per parameter, else libclang's answer there.
     */
    virtual std::vector<MacroRole> macro_roles(const CName &macro, std::string_view name, const std::string &shape,
                                               MacroScope scope) const = 0;

    /**
     * libclang's answer for a call of `name`, `module::name` when `module` is not empty, in `scope` written
     * as `text` (Parser::macro_call_text), when it is a function_macro there: an empty one when its expansion is
     * parenthesized, which is never a type or a declaration; null for any other name.
     */
    virtual const MacroAnswer *macro_call(std::string_view module, std::string_view name, MacroScope scope,
                                          const std::string &text) const = 0;

    /**
     * Whether the call `text` of the function_macro `name`, `module::name` when `module` is not empty, in `scope`,
     * alone at file scope, declares a variable or function.
     */
    virtual bool macro_declares_at_file_scope(std::string_view module, std::string_view name, MacroScope scope,
                                              const std::string &text) const = 0;
};

/**
 * Lex the module's file after its import section into Module::tokens and record its preprocessor lines in
 * Module::directive_lines; false after a lexing error, already reported. A line that defines, removes, saves or restores
 * a macro is reported and left out (spec 2.4).
 */
bool lex_module(Module &module);

/**
 * Remove from `module.tokens`, into Module::skipped_tokens, its conditional preprocessor lines and the lines the C
 * compiler skips, as `kept` says per preprocessor line: whether the lines after it are kept (decide_conditionals).
 * Module::directive_lines then holds the kept preprocessor lines, and Module::skipped each run of skipped lines.
 */
void drop_skipped_lines(Module &module, const std::vector<bool> &kept);

/** Where a preprocessor line of a module stands, by the braces and declarations around it (spec 2.4). */
enum class DirectivePlace : uint8_t {
    FileScope,  // between file-scope declarations
    Items,      // among an impl's or trait's items, which the generated C puts at file scope
    Inside,     // inside a function, struct, union or enum body, an initializer or any other declaration
};

/** The place of each preprocessor line of `tokens`, in order, decided from the tokens alone. */
std::vector<DirectivePlace> directive_places(const std::vector<Token> &tokens);

/**
 * Report each `#include` of a C file among the module's tokens, the lines the build keeps, that stands inside a
 * declaration or a body (spec 2.4): Cove reads preprocessor lines at file scope, so cannot read one at its place.
 * False if there was one; decide_conditionals calls it before the headers are read, as libclang reads such a line at
 * file scope.
 */
bool report_misplaced_includes(const Module &module);

/**
 * Report each `u8` string literal and character constant among the module's tokens, the lines the build keeps (spec
 * 2.4): C23 gives a string literal `char8_t` elements where libclang 18 gives `char`, so Cove cannot give it one type
 * for both compilers, and `u8` is no prefix of Cove's at all.
 */
void report_u8_literals(const Module &module);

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
