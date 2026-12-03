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
 * - `cove_types.h`: the prelude every generated file shares, and the hooks of the mocks (spec 7.9).
 * - `<prefix>.types.cove.h` per import cycle, named after its first module: the types headers of the cycles it
 *   imports, its modules' `import c` headers, then its struct, union, enum and typedef definitions, sorted so each
 *   definition follows the ones it uses by value, with the instances they spell. One header per cycle makes import
 *   cycles work: per-module headers cannot order types across a cycle (spec 2.4).
 * - `<module>.cove.h` per module: its cycle's types header, the instances it spells, then prototypes and `extern`
 *   declarations of its exported functions and variables.
 * - `<module>.c` per module with a definition, `static_assert` or preprocessor line (else a stale one is removed): the
 *   instances it spells, its `#include`, `#error` and `#warning` lines, then its function and variable definitions, with
 *   `#line` directives.
 * - Each instance of a generic struct is defined, guarded, in every file that spells it (spec 8.5).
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
 * The C `module`'s generated file sees before its own, for the C names probe: cove_types.h's prelude, then the
 * `import c` headers of its C file in their order (spec 2.4).
 */
std::string c_file_prefix(const Module &module);

} // namespace cove
