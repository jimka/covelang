// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#pragma once

#include <functional>
#include <map>
#include <string>
#include <sys/types.h>
#include <vector>

#include "support/source.h"

namespace cove {

struct CpuCopy;
struct LinkItem;

/**
 * Run a program and wait for it, without a shell.
 *
 * @param argv - program name (looked up in PATH) followed by its arguments.
 * @param output - if not empty, the file that receives the program's stdout, and its stderr unless `errors` is given.
 * @param errors - if not empty, the file that receives the program's stderr.
 * @returns the exit status, 128 + signal number if it was killed by a signal, or -1 if it could not be started.
 */
int run_process(const std::vector<std::string> &argv, const std::string &output = "", const std::string &errors = "");

/**
 * Run `argv`, without a shell, with its stdout and stderr in two temporary files, read into `out` and `err`.
 *
 * @returns the wait status, or -1 when it could not be started, `err` then saying why, as start_failure does, or that
 * a temporary file for its output cannot be created.
 */
int run_captured(const std::vector<std::string> &argv, std::string &out, std::string &err);

/** Convert a status from waitpid into an exit status as `run_process` returns it. */
int exit_status(int wait_status);

/** How a child that ended with the wait status `status` ended: `strsignal`'s text for a signal, else `exit status N`. */
std::string ending_text(int status);

/**
 * The identity of the command words `words`: each word, then the digest of the file execvp runs for it, which changes
 * with an upgrade of the compiler or a wrapper's edit.
 */
std::string compiler_identity(const std::vector<std::string> &words);

/**
 * Replace cove's process with the executable `exe`, without a shell. `exe` is opened first, then `remove_dir`, if not
 * empty, is removed, so a program may run from a directory that is gone by the time it starts.
 *
 * @param argv - the program's arguments, argv[0] being the name the program sees.
 * @param remove_dir - a directory to remove once `exe` is open, or "".
 * @param restarts - whether its runtime may start it again, as ThreadSanitizer's does: it then inherits its descriptor.
 * Returns only on failure, after reporting "cannot run '<exe>': <reason>".
 */
void exec_program(const std::string &exe, const std::vector<std::string> &argv, const std::string &remove_dir,
                  bool restarts);

/**
 * Start a program in a child process without waiting for it, without a shell, through `posix_spawn`, whose cost does
 * not grow with cove's memory.
 *
 * @param argv - program name, found on PATH as execvp would (find_on_path in cc.cpp), followed by its arguments.
 * @param output - if not empty, the file that receives the program's stdout, and its stderr unless `errors` is given.
 * @param errors - if not empty, the file that receives the program's stderr.
 * @param input - if not empty, the file the program reads as stdin.
 * @returns the child's pid, or -1 if it could not be started, with start_failure saying why: a file of `output` or
 * `errors` could not be opened, or posix_spawn failed.
 */
pid_t start_process(const std::vector<std::string> &argv, const std::string &output, const std::string &errors = "",
                    const std::string &input = "");

/**
 * Why the last start_process that returned -1 could not start: `cannot write '<path>': <reason>` for an output file,
 * else the reason posix_spawn or a file action gave, such as `No such file or directory`, or, for an ENOENT of a
 * program that exists, that its dynamic loader or interpreter does not exist.
 */
std::string start_failure();

/**
 * Create an empty file with a unique name in the temporary directory, `cove-<what>-XXXXXX`; "" if it cannot, with
 * errno saying why, also for a temporary directory that is not one. An `unnamed` file is removed at once and kept open,
 * as `/dev/fd/<n>`, which this process and those it forks reach until they end, when it goes.
 */
std::string make_temp_file(const std::string &what, bool unnamed = false);

/** Read the output a finished child wrote to the file `log`, and delete the file, unless it is an unnamed one. */
std::string take_log(const std::string &log);

/**
 * Split a command string such as `"/opt/my tools/pkg-config" --static` into words as a POSIX shell does, without its
 * expansions: a backslash keeps the next character, `'…'` keeps everything up to its end, and inside `"…"` a backslash
 * keeps only `"`, `\`, `$`, `` ` `` and a newline; a backslash before a newline outside quotes joins the lines.
 */
std::vector<std::string> split_command(const std::string &command);

/**
 * Ask pkg-config for a package's flags: run `$PKG_CONFIG` (default `pkg-config`) with `option`, `--` and
 * `requirements`.
 *
 * @param option - "--cflags" or "--libs".
 * @param requirements - the package's requirements, as written, all given to one run.
 * @param flags - receives the flags it prints, split as split_command splits words.
 * @param said - its stderr is appended to it, also after a run that succeeds.
 * @param why - receives why it could not be started, if so.
 * @returns false if it fails or cannot be started; nothing is reported.
 */
bool pkg_config(const std::string &option, const std::vector<std::string> &requirements,
                std::vector<std::string> &flags, std::string &said, std::string &why);

/** What a package's flags are, or why there are none (CcCommand::package_flags). */
struct PackageFlags {
    std::vector<std::string> cflags;
    std::vector<std::string> ldflags;

    /** What pkg-config wrote to its stderr, warnings of a run that succeeded included. */
    std::string said;

    /** The errors that say why there are no flags, a line each; empty when there are. */
    std::string why;
};

/** A C compiler invocation, without its input and output files. */
struct CcCommand {
    /** The compiler's command words: always {COVE_CLANG}, the clang of libclang's LLVM installation. */
    std::vector<std::string> cc;

    /** Compile flags: the C standard and include directories first, then the user's flags. */
    std::vector<std::string> cflags;

    /** Link flags: the user's flags, then the libraries. */
    std::vector<std::string> ldflags;

    /** Names that `import c` lines without a library declare, each with its place and header, for a failed link. */
    std::map<std::string, std::pair<Loc, std::string>> unlinked = {};

    /** Asks for the flags of a package the program need not use, reporting nothing; the link flags only if `link`. */
    std::function<PackageFlags(const LinkItem &package, bool link)> package_flags;
};

/**
 * Take an exclusive lock on the file `path`, creating it and its directory, and keep it until the descriptor is closed
 * or cove ends, however it ends, or replaces itself with a program. While another process holds it, say so on stderr
 * and wait.
 *
 * @param report - whether to say that it waits, or why it fails; `cove run` on a file builds elsewhere instead.
 * @returns the descriptor, which children do not inherit, or -1 when the directory cannot be made or the file not locked.
 */
int lock_build(const std::string &path, bool report = true);

/**
 * Compile each of `c_files` into `obj_dir/<stem>.o` when it is out of date, at most `jobs` at once (0: one per core),
 * then link `exe` if the commands changed, an object was compiled, `exe` is missing, or the objects differ from
 * those listed in `obj_dir/objects`.
 *
 * An object is out of date when it, its `.d` file from the compiler's `-MD` or its `.sum` file is missing, when a file
 * the `.d` lists cannot be read or the paths and contents of those files no longer match the digest in `.sum`, or
 * when the commands or the identity of the compiler's words (compiler_identity) differ from those stored in
 * `obj_dir/command`. A compiled object whose `.d` file, or a file it lists, cannot be read is a warning, as it is
 * compiled again on every build. `exe` is removed before it is linked again, each
 * `.sum` is written once every compile has succeeded, and `obj_dir/objects` once the link has succeeded. After the link,
 * the files of each object that `obj_dir/objects` listed and this link did not use (`.o`, `.d`, `.sum`, `.log`) are
 * removed.
 *
 * @param started - called once the first compiles have started, so that what it takes costs the build no time; not
 * called when nothing is compiled.
 * @returns false after reporting "C compiler '<cc>' failed (<how it ended>)" if a compile or the link fails, or "could
 * not be started: <reason>" (start_failure), or a file that could not be created or written.
 */
bool compile_incrementally(const CcCommand &cmd, const std::vector<std::string> &c_files, const std::string &obj_dir,
                           const std::string &exe, int jobs, const std::function<void()> &started);

/**
 * The gain warning of `[[cpu]]` (spec 7.18): read `copies`, each set's copy and the flags' copy, from the linked
 * program `exe` with the `llvm-objdump` beside the C compiler, and warn at each set's copy that uses no instruction the
 * flags' copy lacks; warn once that Cove cannot tell when the program cannot be read. A set's copy the program lacks
 * was not compiled, so it has nothing to check.
 *
 * @returns false if a warning was an error (-Werror).
 */
bool check_cpu_gains(const CcCommand &cmd, const std::vector<CpuCopy> &copies, const std::string &exe);

} // namespace cove
