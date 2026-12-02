// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <string>
#include <unordered_map>
#include <vector>

#include "program.h"

// Checked names (spec 2.4): the names name resolution could not place, reported once the C compiler has answered for
// those nothing the frontend reads declares.

namespace cove {

/** What the C compiler says of a name the frontend could not find (probe_c_names). */
enum class CAnswer : uint8_t { Known, Unknown, CannotTell };

/**
 * What the C compiler is asked about a use of a name: `<slot> <name>`, the slot being how many of the module's
 * preprocessor lines come before the use, which decide what the compiler sees there (spec 2.4).
 */
std::string c_query(const Module &module, const NamePath &path);

/** Per module, by Module::index, the distinct c_query of its Unknown findings, in source order; empty if none. */
std::vector<std::vector<std::string>> unknown_names(const Program &program);

/**
 * Report every module's name findings (spec 2.4): TooEarly and WrongKind as errors; an Unknown one by `answers`, an
 * error when the compiler does not know the name, nothing when it does, a warning with `problem` when it cannot tell.
 *
 * @param answers - per module, the answer for each query unknown_names gave; empty when none was asked.
 */
void report_names(const Program &program, const std::vector<std::unordered_map<std::string, CAnswer>> &answers,
                  const std::string &problem);

/** The module that exposes the C name or tag of a NotVisible finding to `module`'s importers (spec 2.2), or null. */
const Module *finding_exposer(const Program &program, const Module &module, const NameFinding &finding);

/**
 * Report a `#define` or, if `undefined`, an `#undef` of `name` on the hoisted preprocessor `line`, which an earlier
 * hoisted `#define` defines: at the top of the `.c`, a macro of the file has one meaning (spec 2.4).
 */
void report_redefined_macro(const DeclGroup &line, const std::string &name, bool undefined);

/**
 * The warning where Cove cannot tell which of several definitions of the macro `name` is in effect (CName::shape_unknown),
 * as after a `#pragma pop_macro`, so `consequence`.
 */
std::string unknown_shape_message(const std::string &name, const std::string &consequence);

/**
 * The error for a name that `macro`, a macro of `module`'s C file, replaces where `module` prints it (replacing_macro):
 * `subject`, which names it, then which file or line defines the macro and what it does there, at a call when
 * `called`, then `fix` (spec 2.4).
 */
std::string macro_collision_message(const Module &module, const std::string &subject, const CName &macro, bool called,
                                    const std::string &fix = "");

} // namespace cove
