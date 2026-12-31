// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <functional>
#include <optional>
#include <ostream>
#include <string>
#include <utility>

#include "program.h"

namespace cove {

/**
 * Answer `cove check --extract` (docs/build/editor-index.md, The extract query): the edits that extract a selection or
 * inline a variable, or why it cannot be done, in tab-separated lines.
 *
 * @param request - `<kind>:<begin>:<end>:<file>`, the kind `variable`, `function` or `inline`, the offsets in
 * bytes from 0; `inline` reads only the first, in or just after the name of a local variable.
 * @param step - one step of indentation, for a new function's body.
 * @returns false after reporting a malformed request.
 */
bool write_extract(const Program &program, const std::string &request, const std::string &step, std::ostream &out);

/**
 * The function definition, at file scope or in an impl, whose body holds bytes `begin` to `end`, with its impl, null
 * at file scope; nulls when there is none, or its body did not parse.
 */
std::pair<Decl *, const ImplDecl *> enclosing_function(const Module &module, uint32_t begin, uint32_t end);

/** A place in a function's body that changes a variable or parameter after its declaration, or may (for_changes). */
struct BodyChange {
    Binding of;               // what it changes, or a part of; nothing for an object without a name
    const Expr *at = nullptr;
    const char *how = "";     // as a refusal says it: "is assigned again"
    char access = 'w';        // `s` for a store, else as in MacroAnswer::accesses, `w` for any use that may store
};

/** Call `f` for each place in the body of `function` that changes a variable or parameter, or may. */
void for_changes(const Decl &function, const std::function<void(const BodyChange &)> &f);

/**
 * The type of the variable or parameter `ref`, or what the function `ref` returns, as declared, its own qualifiers
 * aside, around a tab for a name; none for text that means nothing outside the function around it.
 */
std::optional<std::string> declared_around(const SourceFile &file, const Binding &ref);

/**
 * What `function` returns, as its declaration writes it before the name: `int (*` where the type goes on after the
 * parameters.
 */
std::string returned_text(const SourceFile &file, const Decl &function);

} // namespace cove
