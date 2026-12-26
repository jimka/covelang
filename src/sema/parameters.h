// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <ostream>
#include <string>

namespace cove {

/**
 * Answer `cove check --extract parameters:<list>` (docs/build/editor-index.md, The extract query): each parameter of a
 * list typed in an editor, of no file and no program, or why it is no parameter list, in tab-separated lines.
 */
void write_parameters(const std::string &list, std::ostream &out);

} // namespace cove
