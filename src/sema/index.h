// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <ostream>

#include "program.h"

namespace cove {

/**
 * Write the editor index of `cove check --index` (docs/build.md, The editor index): one tab-separated line per name in
 * each module's file, in the order of the modules and of the names in each file; then, sorted, a line per member of
 * each type those lines name and the lines of what `m::name` reaches through each imported module (spec 2.5); last a
 * line per pair of modules where the first can call the second's impls (spec 3.5). The program is not const because
 * an instance's fields are built on first use.
 */
void write_index(Program &program, std::ostream &out);

} // namespace cove
