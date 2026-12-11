// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <ostream>
#include <string>

#include "program.h"

namespace cove {

/**
 * Answer `cove check --extract` (docs/build/editor-index.md, The extract query): what extracting a selection needs, or
 * why it cannot be done, in tab-separated lines.
 *
 * @param request - `<kind>:<begin>:<end>:<file>`, the kind `variable` or `function`, the offsets in bytes from 0.
 * @returns false after reporting a malformed request.
 */
bool write_extract(const Program &program, const std::string &request, std::ostream &out);

} // namespace cove
