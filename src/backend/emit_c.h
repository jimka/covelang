#pragma once

#include <string>
#include <vector>

#include "program.h"

namespace cove {

/** Name of the generated header that holds every module's type definitions. */
inline constexpr const char *TYPES_HEADER = "cove_types.h";

/**
 * Backend v0: write the program as C (spec 7.4).
 *
 * Output, all in `out_dir`:
 * - `cove_types.h`: every module's struct, union, enum and typedef definitions, sorted so each definition follows the
 *   ones it uses by value. One shared header makes import cycles work: per-module headers cannot order types
 *   across a cycle.
 * - `<module>.h` per module: prototypes and `extern` declarations of its exported functions and variables.
 * - `<module>.c` per module: its function and variable definitions, with `#line` directives.
 *
 * Module file names use the mangling prefix, so `net::http` becomes `net__http.c`.
 *
 * @param c_files - receives the paths of the generated .c files.
 * @returns false if an error was reported.
 */
bool emit_program(const Program &program, const std::string &out_dir, std::vector<std::string> &c_files);

} // namespace cove
