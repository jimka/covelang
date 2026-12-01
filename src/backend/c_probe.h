// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <string>
#include <unordered_map>
#include <vector>

#include "backend/cc.h"
#include "program.h"
#include "sema/names.h"

namespace cove {

/**
 * Ask the C compiler of `cmd`, in one `-fsyntax-only` run over probe files in `c_dir`, whether each module's C file
 * knows each of its `names`, through the answers `cove-c-probe.cache` keeps; set `problem` when it cannot tell.
 *
 * @param names - per module, by Module::index, the names to ask about (unknown_names).
 * @returns per module, the answer for each of its names.
 */
std::vector<std::unordered_map<std::string, CAnswer>> probe_c_names(const Program &program, const CcCommand &cmd,
                                                                   const std::string &c_dir,
                                                                   const std::vector<std::vector<std::string>> &names,
                                                                   std::string &problem);

/**
 * Preprocess each module whose own preprocessor lines hold a conditional with the C compiler of `cmd` and the build's
 * flags, in one `-E` run over probe files in `c_dir`, through the answers `cove-c-kept.cache` keeps, and drop the lines
 * it skips (drop_skipped_lines), so that every later stage, libclang's reading included, sees the lines the build
 * compiles (spec 2.4); then report each `#include` those lines hold inside a body (report_misplaced_includes).
 *
 * @returns false after reporting the compiler's errors at their places, why the compiler could not tell, or a
 * misplaced `#include`.
 */
bool decide_conditionals(Program &program, const CcCommand &cmd, const std::string &c_dir);

} // namespace cove
