#pragma once

#include "program.h"

namespace cove {

/**
 * Name resolution: give every name in every module its C spelling.
 *
 * Each name resolves to a local (kept as written), a module-level symbol (its mangled name, spec 3.6), or nothing.
 * Unresolved unqualified names are assumed to come from C headers or macros and are emitted as written, because the
 * frontend cannot see into headers until libclang support lands (spec 2.4). Qualified names must resolve through an
 * import (spec 2.5).
 *
 * Member access is left alone: resolving `.m` needs types, which is the type checker's job (spec 3.4, 4.1).
 *
 * @returns false if any error was reported.
 */
bool resolve_names(Program &program);

} // namespace cove
