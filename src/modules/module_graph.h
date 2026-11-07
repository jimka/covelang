#pragma once

#include <ostream>
#include <string>

#include "program.h"

namespace cove {

/**
 * Discover every module reachable from the entry file and compute the build order.
 *
 * Runs only the import pre-pass on each file (spec 2.1). A module's name is its path relative to the source root,
 * so `root/net/http.cove` is `net::http`, and `import net::http;` looks for that file.
 *
 * @param entry_path - the program's entry file.
 * @param root - the source root; empty means the entry file's directory.
 * @param program - receives the modules and build order.
 * @returns false if any module is missing or malformed; errors are already reported.
 */
bool load_program(const std::string &entry_path, const std::string &root, Program &program);

/** Print each module's imports and the build order, for `cove deps`. */
void print_module_graph(const Program &program, std::ostream &out);

} // namespace cove
