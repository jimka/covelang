// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <string>
#include <unordered_map>
#include <vector>

#include "backend/cc.h"
#include "program.h"
#include "sema/check.h"
#include "sema/names.h"

namespace cove {

/**
 * Ask libclang whether each module's C file knows each of its `names` (spec 2.4), through `program.c_reader`, whose
 * answers the header cache's answers files keep; sets `program.c_names_problem` when it cannot tell, and
 * `program.c_library_headers` for each name whose answer's note names the header of a C library function
 * (INCLUDE_HEADER).
 *
 * @param names - per module, by Module::index, the names to ask about (unknown_names).
 * @returns per module, the answer for each of its names.
 */
std::vector<std::unordered_map<std::string, CAnswer>> probe_c_names(Program &program,
                                                                   const std::vector<std::vector<std::string>> &names);

/**
 * Ask `reader`, with the build's flags, which lines the own conditionals keep of each module whose own preprocessor
 * lines hold a conditional or an `#error`, through the answers `cove-c-kept.cache` in `c_dir` keeps, and drop the lines
 * libclang skips (drop_skipped_lines), so that every later stage, the headers' reading included, sees the lines the
 * build compiles (spec 2.4). Sets `program.preprocessed_files` to the files the parses included, also when one fails.
 *
 * @param cmd - the build's command, whose flags key the cache.
 * @returns false after reporting libclang's errors at their places, or why it could not tell.
 */
bool decide_conditionals(Program &program, CReader &reader, const CcCommand &cmd, const std::string &c_dir);

/** libclang's answer for the Cove enum `question.tag`, asked with its definition in `question.module` (spec 7.4). */
EnumAnswer enum_underlying(Program &program, const EnumQuestion &question);

} // namespace cove
