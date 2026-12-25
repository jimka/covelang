// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include "program.h"

namespace cove {

/**
 * Type checking (architecture stage 4): give every expression in every module its semantic type.
 *
 * Records auto-deref on `.` for the emitter (spec 4.1), warns about ignored results of Cove functions (spec 6), and
 * checks multiple return values: where a call returning several values may appear, `return` lists and destructuring
 * (spec 6.2–6.4).
 * Names the frontend cannot see, such as function-like macros, have unknown type, which spreads and turns off
 * auto-deref and diagnostics.
 *
 * @returns false if any error was reported (warnings count only under -Werror).
 */
bool check_types(Program &program);

} // namespace cove
