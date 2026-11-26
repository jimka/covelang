// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <ostream>

#include "program.h"

namespace cove {

/**
 * Write the editor index of `cove check --index` (docs/build.md, The editor index): one tab-separated line per name in
 * each module's file, in the order of the modules and of the names in each file.
 */
void write_index(const Program &program, std::ostream &out);

} // namespace cove
