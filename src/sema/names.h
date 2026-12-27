// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <optional>
#include <string>

#include "program.h"

// Checked names (spec 2.4): the names name resolution could not place, reported once the C compiler has answered for
// those nothing the frontend reads declares.

namespace cove {

/**
 * libclang's answer for `path`, a name that name resolution placed nowhere (NameProblem::Unknown), asked after
 * `module`'s C file; nullopt for any other path (spec 2.4).
 */
std::optional<CAnswer> c_name_answer(const Program &program, const Module &module, const NamePath &path);

/**
 * Report every module's name findings (spec 2.4): WrongKind as an error; an Unknown one by the C compiler's answer
 * (c_name_answer): nothing when the compiler knows the name, a warning with UNPARSED_FLAGS when it cannot tell, else an
 * error, with a note naming the header clang records (INCLUDE_HEADER) when the name is a C library function used as a
 * value and the module's C file knows it with that header included after it (CReader::name_question).
 */
void report_names(const Program &program);

/**
 * Settle `leaf`, a name or member printed in an expansion call of `module`'s source, by `uses`, how C uses it in one
 * printing (spec 2.4): rebind a C name C leaves a name to the declaration the macro hides, or report it where none is;
 * warn of a macro in place of what the module sees where C calls it;
 * report a local or member C calls, and warn where Cove cannot tell; only what `uses` adds to Expr::uses acts.
 */
void settle_expansion(const Program &program, const Module &module, Expr &leaf, uint8_t uses);

/** Warn that `path`, or a name its macro reads, is another record in this module's C than `other`'s passes on (2.4). */
void report_passed_other(const NamePath &path, const PassedOther &other);

/**
 * The module that exposes the C name or tag `key` to its importers (spec 2.2): the first of the modules of `module`'s
 * C file's header lines whose exports hold it, else the first in build order whose do, so a module that imports
 * `module` comes last; not one that `module` imports, which exposes another record of the name; null if none.
 */
const Module *exposing_module(const Program &program, const Module &module, const std::string &key);

/**
 * The warning where Cove cannot tell which of several definitions of the macro `name` is in effect (CName::shape_unknown),
 * as after a header's `#pragma pop_macro`, so `consequence`.
 */
std::string unknown_shape_message(const std::string &name, const std::string &consequence);

/** The error where C code printed for `written`, by its C name `name`, would read a local declared on `line` (spec 2.5). */
std::string hidden_c_name_message(const std::string &written, const std::string &name, uint32_t line);

/**
 * The error for a declaration of `name` that copies of the `defer` on `line` would see, which uses the name written, or
 * as `through` says, ` through 'M'` for a macro `M` (spec 7.12).
 */
std::string capture_message(const std::string &name, uint32_t line, const std::string &through = "");

/**
 * The error for a name that `macro`, a macro of a module's C file, replaces where the module prints it
 * (CMeaning::expands): `subject`, which names it, then what defines the macro and what it does there, at a call when
 * `called`, then `fix` (spec 2.4).
 */
std::string macro_collision_message(const std::string &subject, const CName &macro, bool called,
                                    const std::string &fix = "");

} // namespace cove
