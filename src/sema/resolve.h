// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include "program.h"

namespace cove {

/**
 * Fill `module.kept_in_place`, the first preprocessor line that does not stand between file-scope declarations, other
 * than a `#pragma` or `#line`, and `module.macro_lines`, each `#define` and `#undef` with whether it is hoisted to the
 * top of the `.c`, from the tokens the build keeps (directive_places, spec 2.4): run before pass 1, whose parser reads
 * a macro call as the C that Cove prints there sees it (TypeOracle::function_macro).
 */
void find_macro_lines(Module &module);

/**
 * Name resolution: bind every name in every module to what it denotes.
 *
 * Each name resolves to a local (NamePath::local), a module-level symbol (NamePath::sym; the backend prints its
 * mangled name, spec 3.6), or nothing.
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
