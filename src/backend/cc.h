// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <string>
#include <sys/types.h>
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

/** Convert a status from waitpid into an exit status as `run_process` returns it. */
int exit_status(int wait_status);

/**
 * Replace cove's process with the executable `exe`, without a shell. `exe` is opened first, then `remove_dir`, if not
 * empty, is removed, so a program may run from a directory that is gone by the time it starts.
 *
 * @param argv - the program's arguments, argv[0] being the name the program sees.
 * @param remove_dir - a directory to remove once `exe` is open, or "".
 * Returns only on failure, after reporting "cannot run '<exe>': <reason>".
 */
void exec_program(const std::string &exe, const std::vector<std::string> &argv, const std::string &remove_dir);

/**
 * Start a program in a child process without waiting for it, without a shell.
 *
 * @param argv - program name (looked up in PATH) followed by its arguments.
 * @param output - if not empty, the file that receives the program's stdout and stderr.
 * @param time_limit - if not 0, the child reads /dev/null, gets SIGALRM after this many seconds and writes no core
 * file (a soft RLIMIT_CORE of 0), as a test's process does.
 * @returns the child's pid, or -1 if it could not be started.
 */
pid_t start_process(const std::vector<std::string> &argv, const std::string &output, unsigned time_limit = 0);

/** Read the output a finished child wrote to the file `log`, and delete the file. */
std::string take_log(const std::string &log);

/** Split a command string such as "ccache gcc" on whitespace. Quoting is not supported. */
std::vector<std::string> split_command(const std::string &command);

/**
 * Ask pkg-config for a package's flags: run `$PKG_CONFIG` (default `pkg-config`) with `option` and `package`.
 *
 * @param option - "--cflags" or "--libs".
 * @param flags - receives the flags it prints, split on whitespace.
 * @returns false after copying the tool's output to stderr if it fails or cannot be started.
 */
bool pkg_config(const std::string &option, const std::string &package, std::vector<std::string> &flags);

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

/**
 * Compile each of `c_files` into `obj_dir/<stem>.o` when it is out of date, at most `jobs` at once (0: one per core),
 * then link `exe` if the commands changed, an object was compiled, `exe` is missing, or the objects differ from
 * those listed in `obj_dir/objects`.
 *
 * An object is out of date when it, its `.d` file from the compiler's `-MD` or its `.sum` file is missing, when a file
 * the `.d` lists cannot be read or the paths and contents of those files no longer match the digest in `.sum`, or
 * when the commands differ from those stored in `obj_dir/command`. `exe` is removed before it is linked again, each
 * `.sum` is written once every compile has succeeded, and `obj_dir/objects` once the link has succeeded. After the link,
 * the files of each object that `obj_dir/objects` listed and this link did not use (`.o`, `.d`, `.sum`, `.log`) are
 * removed.
 *
 * @returns false after reporting "C compiler '<cc>' failed" if a compile or the link fails, or after reporting a file
 * that could not be created or written.
 */
bool compile_incrementally(const CcCommand &cmd, const std::vector<std::string> &c_files, const std::string &obj_dir,
                           const std::string &exe, int jobs);

} // namespace cove
