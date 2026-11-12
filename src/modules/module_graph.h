#pragma once

#include <ostream>
#include <string>
#include <vector>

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
 * @param library_dirs - searched in order after `root`, from library_dirs().
 * @param program - receives the modules and build order.
 * @returns false if any module is missing or malformed; errors are already reported.
 */
bool load_program(const std::string &entry_path, const std::string &root, const std::vector<std::string> &library_dirs,
                  Program &program);

/**
 * The directories searched for modules after the source root: each COVE_PATH entry, then the system directory
 * (spec 2.6). Each is absolute, so the list stays valid after a project command changes directory, except the
 * default system directory where /proc/self/exe cannot be read (outside Linux): set COVE_HOME there.
 */
std::vector<std::string> library_dirs();

/** Print each module's imports and the build order, for `cove deps`. */
void print_module_graph(const Program &program, std::ostream &out);

} // namespace cove
