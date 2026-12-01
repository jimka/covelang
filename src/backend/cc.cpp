// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "backend/cc.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <map>
#include <sstream>
#include <sys/resource.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

#include "modules/imports.h"
#include "support/diag.h"
#include "support/source.h"

namespace fs = std::filesystem;

namespace cove {

namespace {

/** Exit status a shell reports for a process killed by signal N is 128 + N; run_process follows that convention. */
constexpr int SIGNAL_EXIT_BASE = 128;

/** Permissions of a file created for a child's output: rw-r--r--, before the umask, as a shell's `>` uses. */
constexpr mode_t OUTPUT_FILE_MODE = 0644;

/** In a forked child, send stdout and stderr to `path`; exit the child if the file cannot be opened. */
void redirect_output(const std::string &path) {
    int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC, OUTPUT_FILE_MODE);

    if (fd < 0) {
        std::perror(path.c_str());
        _exit(EXEC_FAILED_STATUS);
    }

    dup2(fd, STDOUT_FILENO);
    dup2(fd, STDERR_FILENO);
    close(fd);
}

/** Report that a compile or link ended with nonzero `status`, below 0 if the compiler could not start; returns false. */
bool report_cc_failure(const CcCommand &cmd, int status) {
    error_general("C compiler '" + join_path(cmd.cc, " ") + "' failed" + (status < 0 ? " to start" : ""));

    return false;
}

/** A compile to run: its command and its object. */
struct CompileJob {
    /** The compiler command, ending with the C file, its object and its dependency file. */
    std::vector<std::string> argv;

    /**
     * The object's path without `.o`: compiling writes `<base>.o` and `<base>.d`, and `<base>.log` receives the
     * compiler's output until the compile finishes; `<base>.sum` records the object's inputs.
     */
    std::string base;
};

/** A digest of the path and content of each file `depfile` lists, or "" if it or one of those files cannot be read. */
std::string input_digest(const std::string &depfile) {
    std::unique_ptr<SourceFile> deps = load_source(depfile);
    size_t colon = deps == nullptr ? std::string::npos : deps->text.find(':');

    if (colon == std::string::npos) {
        return "";
    }

    std::vector<std::string> inputs;

    // The rule's prerequisites follow its first `:`, separated by whitespace and `\` line continuations.
    for (const std::string &input : split_command(deps->text.substr(colon + 1))) {
        // A `header:` rule that -MP adds after the first rule ends the list.
        if (input.ends_with(':')) {
            break;
        }

        if (input != "\\") {
            inputs.push_back(input);
        }
    }

    return files_digest(inputs);
}

/** True if `<base>.o`, `.sum` or `.d` is missing, or the files the `.d` lists no longer match the digest in `.sum`. */
bool object_is_stale(const std::string &base) {
    std::error_code ec;
    std::unique_ptr<SourceFile> recorded = load_source(base + ".sum");

    // An empty record, written when a listed file could not be read, matches nothing. The headers are read last.
    return recorded == nullptr || recorded->text.empty() || !fs::exists(base + ".o", ec) ||
           recorded->text != input_digest(base + ".d");
}

/** True if `exe` is missing, or the record of the objects it was linked from is missing or differs from `linked`. */
bool executable_is_stale(const std::string &exe, const std::string &record, const std::string &linked) {
    std::error_code ec;
    std::unique_ptr<SourceFile> recorded = load_source(record);

    return recorded == nullptr || recorded->text != linked || !fs::exists(exe, ec);
}

/** Remove the files of each object `record` lists and `objects` does not, then write `linked` there; false on error. */
bool remove_stale_objects(const std::string &record, const std::vector<std::string> &objects, const std::string &linked) {
    std::error_code ec;

    for (const std::string &object : dropped_lines(record, objects)) {
        for (const char *suffix : {".o", ".d", ".sum", ".log"}) {
            fs::remove(fs::path(object).replace_extension(suffix), ec);
        }
    }

    return write_file(record, linked);
}

/**
 * Run `jobs` with at most `max_running` at once. After a failure no new job starts, but the running ones finish.
 *
 * @returns 0 if every job succeeded, -1 if one could not be started, or else 1.
 */
int run_parallel(const std::vector<CompileJob> &jobs, size_t max_running) {
    std::map<pid_t, std::string> running_logs;
    std::string last_output;
    size_t next = 0;
    int result = 0;

    while (!running_logs.empty() || (result == 0 && next < jobs.size())) {
        if (result == 0 && next < jobs.size() && running_logs.size() < max_running) {
            const CompileJob &job = jobs[next++];
            std::string log = job.base + ".log";
            pid_t pid = start_process(job.argv, log);
            result = pid < 0 ? -1 : 0;

            if (pid >= 0) {
                running_logs[pid] = log;
            }

            continue;
        }

        // Waiting for any child is safe: the compiles are the only children cove has running here.
        int status = 0;
        pid_t pid = waitpid(-1, &status, 0);

        if (pid < 0 && errno == EINTR) {
            continue;
        }

        if (pid < 0) {
            return -1;
        }

        result = result == 0 && exit_status(status) != 0 ? 1 : result;
        std::string output = take_log(running_logs[pid]);
        running_logs.erase(pid);

        // Compiles that fail the same way, as they all do when the compiler is missing, print their output once.
        if (output != last_output) {
            std::fputs(output.c_str(), stderr);
            last_output = output;
        }
    }

    return result;
}

/**
 * The compiles that bring the objects for `c_files` in `obj_dir` up to date.
 *
 * @param all - compile every file, as the commands changed.
 * @param objects - receives every object's path, compiled or not, for the link.
 */
std::vector<CompileJob> stale_compiles(const CcCommand &cmd, const std::vector<std::string> &c_files,
                                       const std::string &obj_dir, bool all, std::vector<std::string> &objects) {
    std::vector<CompileJob> compiles;

    for (const std::string &c_file : c_files) {
        std::string base = obj_dir + "/" + fs::path(c_file).stem().string();
        objects.push_back(base + ".o");

        if (all || object_is_stale(base)) {
            CompileJob &job = compiles.emplace_back(CompileJob{.argv = cmd.cc, .base = base});
            job.argv.insert(job.argv.end(), cmd.cflags.begin(), cmd.cflags.end());
            job.argv.insert(job.argv.end(), {"-c", c_file, "-o", base + ".o", "-MD", "-MF", base + ".d"});
        }
    }

    return compiles;
}

/** The compile and link commands, one per line, as stored in the stamp file that detects a change of either. */
std::string command_stamp(const CcCommand &cmd) {
    std::string cc = join_path(cmd.cc, " ");

    return cc + " " + join_path(cmd.cflags, " ") + "\n" + cc + " " + join_path(cmd.ldflags, " ") + "\n";
}

/** The pointers execvp and fexecve take: each argument's text, then a null pointer. */
std::vector<char *> c_argv(const std::vector<std::string> &argv) {
    std::vector<char *> args;

    for (const std::string &arg : argv) {
        args.push_back(const_cast<char *>(arg.c_str()));
    }

    args.push_back(nullptr);

    return args;
}

} // namespace

int exit_status(int wait_status) {
    if (WIFSIGNALED(wait_status)) {
        return SIGNAL_EXIT_BASE + WTERMSIG(wait_status);
    }

    return WIFEXITED(wait_status) ? WEXITSTATUS(wait_status) : -1;
}

pid_t start_process(const std::vector<std::string> &argv, const std::string &output, unsigned time_limit) {
    std::vector<char *> args = c_argv(argv);
    std::fflush(nullptr);
    pid_t pid = fork();

    if (pid == 0) {
        if (!output.empty()) {
            redirect_output(output);
        }

        // A pending alarm survives exec, so it ends the child even if cove dies. The child writes no core file, so
        // an expected abort costs no dump.
        if (time_limit != 0) {
            int empty = open("/dev/null", O_RDONLY);
            rlimit core{};

            dup2(empty, STDIN_FILENO);
            close(empty);
            alarm(time_limit);
            getrlimit(RLIMIT_CORE, &core);
            core.rlim_cur = 0;
            setrlimit(RLIMIT_CORE, &core);
        }

        execvp(args[0], args.data());
        std::perror(args[0]);
        _exit(EXEC_FAILED_STATUS);
    }

    return pid;
}

std::string take_log(const std::string &log) {
    std::unique_ptr<SourceFile> file = load_source(log);
    std::error_code ec;
    fs::remove(log, ec);

    return file != nullptr ? file->text : "";
}

int run_process(const std::vector<std::string> &argv, const std::string &output) {
    pid_t pid = start_process(argv, output);
    int status = 0;

    if (pid < 0 || waitpid(pid, &status, 0) < 0) {
        return -1;
    }

    return exit_status(status);
}

void exec_program(const std::string &exe, const std::vector<std::string> &argv, const std::string &remove_dir) {
    // Opened first, so the program still runs once its directory is removed. Not inherited by the program.
    int fd = open(exe.c_str(), O_RDONLY | O_CLOEXEC);

    if (fd < 0) {
        error_general("cannot run '" + exe + "': " + std::strerror(errno));

        return;
    }

    std::error_code ignored;

    if (!remove_dir.empty()) {
        fs::remove_all(remove_dir, ignored);
    }

    std::vector<char *> args = c_argv(argv);
    std::fflush(nullptr);
    fexecve(fd, args.data(), environ);
    error_general("cannot run '" + exe + "': " + std::strerror(errno));
}

std::vector<std::string> split_command(const std::string &command) {
    std::istringstream in(command);
    std::vector<std::string> words;
    std::string word;

    while (in >> word) {
        words.push_back(word);
    }

    return words;
}

bool pkg_config(const std::string &option, const std::string &package, std::vector<std::string> &flags) {
    const char *tool = std::getenv("PKG_CONFIG");
    std::vector<std::string> argv = split_command(tool != nullptr && *tool != '\0' ? tool : "pkg-config");
    argv.insert(argv.end(), {option, "--", package});

    // mkstemp creates a file with a unique name for the output.
    std::string output = (fs::temp_directory_path() / "cove-pkg-config-XXXXXX").string();
    int fd = mkstemp(output.data());

    if (fd < 0) {
        error_general("cannot create a temporary file for pkg-config's output");

        return false;
    }

    close(fd);
    int status = run_process(argv, output);
    std::string text = take_log(output);

    if (status != 0) {
        std::fputs(text.c_str(), stderr);

        return false;
    }

    std::vector<std::string> words = split_command(text);
    flags.insert(flags.end(), words.begin(), words.end());

    return true;
}

bool compile_and_link(const CcCommand &cmd, const std::vector<std::string> &c_files, const std::string &exe) {
    std::vector<std::string> argv = cmd.cc;
    argv.insert(argv.end(), cmd.cflags.begin(), cmd.cflags.end());
    argv.insert(argv.end(), c_files.begin(), c_files.end());
    argv.insert(argv.end(), {"-o", exe});
    argv.insert(argv.end(), cmd.ldflags.begin(), cmd.ldflags.end());

    int status = run_process(argv);

    return status == 0 || report_cc_failure(cmd, status);
}

bool compile_incrementally(const CcCommand &cmd, const std::vector<std::string> &c_files, const std::string &obj_dir,
                           const std::string &exe, int jobs) {
    std::error_code ec;
    fs::create_directories(obj_dir, ec);

    if (ec) {
        error_general("cannot create '" + obj_dir + "': " + ec.message());

        return false;
    }

    std::string stamp = command_stamp(cmd);
    std::unique_ptr<SourceFile> old_stamp = load_source(obj_dir + "/command");
    bool commands_changed = old_stamp == nullptr || old_stamp->text != stamp;
    std::vector<std::string> objects;
    std::vector<CompileJob> compiles = stale_compiles(cmd, c_files, obj_dir, commands_changed, objects);
    std::string linked = join_path(objects, "\n") + "\n";
    bool relink = commands_changed || !compiles.empty() || executable_is_stale(exe, obj_dir + "/objects", linked);

    // Until every compile succeeds, no stamp: the next build, whatever its commands, then compiles every object again.
    if (commands_changed) {
        fs::remove(obj_dir + "/command", ec);
    }

    // Likewise an object being compiled has no record and the executable is gone until the build succeeds, so a failed
    // or interrupted build is compiled and linked again by the next one.
    for (const CompileJob &job : compiles) {
        fs::remove(job.base + ".sum", ec);
    }

    if (relink) {
        fs::remove(exe, ec);
    }

    // hardware_concurrency() is 0 when the core count is unknown; then compile one file at a time.
    size_t cores = std::max(std::thread::hardware_concurrency(), 1U);
    int status = run_parallel(compiles, jobs > 0 ? static_cast<size_t>(jobs) : cores);

    if (status != 0) {
        return report_cc_failure(cmd, status);
    }

    if (commands_changed && !write_file(obj_dir + "/command", stamp)) {
        return false;
    }

    for (const CompileJob &job : compiles) {
        if (!write_file(job.base + ".sum", input_digest(job.base + ".d"))) {
            return false;
        }
    }

    if (!relink) {
        return true;
    }

    CcCommand link{.cc = cmd.cc, .cflags = {}, .ldflags = cmd.ldflags};

    return compile_and_link(link, objects, exe) && remove_stale_objects(obj_dir + "/objects", objects, linked);
}

} // namespace cove
