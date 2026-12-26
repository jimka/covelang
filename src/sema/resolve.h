// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include "program.h"

namespace cove {

/**
 * Name resolution: bind every name in every module to what it denotes.
 *
 * Each name's Binding (NamePath::to) is a local, a module-level symbol, whose mangled name the backend prints (spec
 * 3.6), a C header's declaration, or nothing.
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
