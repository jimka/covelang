#pragma once

#include <string>

namespace cove {

/**
 * `cove init`: create cove.project, source/main.cove and a .gitignore entry for build/, and set up git.
 *
 * @param dir - the project directory, created if missing; "" means the current directory.
 * @returns false after reporting an error.
 */
bool init_project(const std::string &dir);

} // namespace cove
