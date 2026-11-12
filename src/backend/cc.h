#pragma once

#include <string>
#include <vector>

namespace cove {

/** Exit status of the child when execvp fails, matching the shell's "command not found". */
inline constexpr int EXEC_FAILED_STATUS = 127;

/**
 * Run a program and wait for it, without a shell.
 *
 * @param argv - program name (looked up in PATH) followed by its arguments.
 * @param output - if not empty, the file that receives the program's stdout and stderr.
 * @returns the exit status, 128 + signal number if it was killed by a signal, or -1 if it could not be started.
 */
int run_process(const std::vector<std::string> &argv, const std::string &output = "");

/** Split a command string such as "ccache gcc" on whitespace. Quoting is not supported. */
std::vector<std::string> split_command(const std::string &command);

/** A C compiler invocation, without its input and output files. */
struct CcCommand {
    /** The compiler's command words, such as {"ccache", "gcc"}. */
    std::vector<std::string> cc;

    /** Compile flags: the C standard and include directories first, then the user's flags. */
    std::vector<std::string> cflags;

    /** Link flags: the user's flags, then the libraries. */
    std::vector<std::string> ldflags;
};

/**
 * Compile and link C files into an executable in one compiler call.
 *
 * @param exe - the executable to write.
 * @returns false after reporting "C compiler '<cc>' failed" if the compiler fails.
 */
bool compile_and_link(const CcCommand &cmd, const std::vector<std::string> &c_files, const std::string &exe);

} // namespace cove
