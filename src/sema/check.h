#pragma once

#include "program.h"

namespace cove {

/**
 * Type checking (architecture stage 4): give every expression in every module its semantic type.
 *
 * Records auto-deref on `.` for the emitter (spec 4.1) and warns about ignored results of Cove functions (spec 6).
 * Names from C headers and macros have unknown type, which spreads and turns off auto-deref and diagnostics.
 *
 * @returns false if any error was reported (warnings count only under -Werror).
 */
bool check_types(Program &program);

} // namespace cove
