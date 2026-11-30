// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <string>
#include <vector>

#include "program.h"

namespace cove {

/**
 * Backend v0: write the program as C (spec 7.4).
 *
 * Output, all in `out_dir`:
 * - `cove_types.h`: every module's struct, union, enum and typedef definitions, sorted so each definition follows the
 *   ones it uses by value. One shared header makes import cycles work: per-module headers cannot order types
 *   across a cycle.
 * - `<module>.h` per module: prototypes and `extern` declarations of its exported functions and variables.
 * - `<module>.c` per module with a definition, `static_assert` or preprocessor line (else a stale one is removed): its
 *   function and variable definitions, with `#line` directives.
 * - `cove-generated`: the names of the files above, one per line. The next run removes each listed file it no longer
 *   writes, if the file still starts with cove's banner.
 *
 * Module file names use the mangling prefix, so `net::http` becomes `net__http.c`.
 *

 * Printing finds the copies of generic functions and the instances of generic structs (spec 8.5) and interns their
 * types, so the program is not const.
 *
 * @param out_dir - the directory to write into, or "" to write nothing (cove check), which still prints the program for
 * the errors printing finds.
 * @param c_files - receives the paths of the generated .c files.
 * @returns false if an error was reported.
 */
bool emit_program(Program &program, const std::string &out_dir, std::vector<std::string> &c_files);

/**
 * The C every module's generated file sees before its own, for the C names probe: cove_types.h's prelude, every
 * `import c` header in its order and the hoisted `#include`s.
 */
std::string c_file_prefix(const Program &program);

} // namespace cove
