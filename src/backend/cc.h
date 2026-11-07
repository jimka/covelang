#pragma once

#include <string>
#include <vector>

namespace cove {

/**
 * Run a program and wait for it, without a shell.
 *
 * @param argv - program name (looked up in PATH) followed by its arguments.
 * @returns the exit status, 128 + signal number if it was killed by a signal, or -1 if it could not be started.
 */
int run_process(const std::vector<std::string> &argv);

/** Split a command string such as "ccache gcc" on whitespace. Quoting is not supported. */
std::vector<std::string> split_command(const std::string &command);

} // namespace cove
