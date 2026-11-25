// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <string>

#include "program.h"

// Private to declaration collection: shared by collect.cpp (module symbols, imports, collisions) and
// collect_impls.cpp (impl blocks, spec 3).

namespace cove {

/** How a symbol is described in diagnostics: "function 'f'", "trait 'Measure'", "function 'Vec2::new'". */
std::string describe_symbol(const Symbol &sym);

/** The C name given by `[[export("name")]]` on either attribute list, or empty; reports a malformed attribute. */
std::string export_name(const Attributes &group_attrs, const Attributes &decl_attrs);

/** Collect every impl block into Program::impls and check spec 3.2, 3.3 (one impl per trait) and 3.5 (orphan rule). */
void collect_impls(Program &program);

} // namespace cove
